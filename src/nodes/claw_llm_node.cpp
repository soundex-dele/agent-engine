#include "agent_engine/nodes/claw_llm_node.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_engine/composition/agent_runtime_dependencies.h"  // AgentRuntimeDependencies (members)
#include "agent_engine/llm/llm_provider.h"  // LLMProvider::Response/StreamChunk
#include "agent_engine/tools/tool_manager.h"  // Tool::Info
#include "agent_engine/protocol/result.h"  // ErrorCode, AgentError
#include "agent_engine/runtime/agent_events.h"
#include "utils/logger.h"

namespace agent_engine {

namespace {

// Tag for LOG_* calls in this translation unit. Matches the convention used by
// agent_workflow_node.cpp (file-level TAG constant).
static const std::string TAG = "ClawLLMNode";

// Clip a string to maxLen characters for logging, appending the original byte
// count when truncated. Full prompts / completions can be tens of KB; this
// keeps the log readable while still signaling size.
std::string truncateForLog(const std::string& s, std::size_t maxLen = 200) {
    if (s.size() <= maxLen) return s;
    return s.substr(0, maxLen) + "...(" + std::to_string(s.size()) + " bytes)";
}

// Human-readable name for a MessageRole (the enum has no stream operator).
const char* roleToString(agent_engine::MessageRole role) {
    switch (role) {
        case agent_engine::MessageRole::SYSTEM:    return "system";
        case agent_engine::MessageRole::USER:      return "user";
        case agent_engine::MessageRole::ASSISTANT: return "assistant";
        case agent_engine::MessageRole::TOOL:      return "tool";
    }
    return "unknown";
}

// Resolve the claw LLM provider for the configured provider name, falling back
// to the default provider when the configured name is not registered. Returns
// nullptr when no provider is available at all.
agent_engine::LLMProvider* resolveProvider(
    agent_engine::LLMManager* manager,
    const std::string& configuredProvider) {
    if (manager == nullptr) {
        LOG_WARN(TAG, "resolveProvider: LLMManager is null, cannot resolve a provider");
        return nullptr;
    }
    if (!configuredProvider.empty()) {
        if (auto* p = manager->getProvider(configuredProvider)) {
            LOG_INFO(TAG, "resolveProvider: resolved configured provider '"
                              << configuredProvider << "'");
            return p;
        }
        // Configured name not registered: fall through to the default.
        LOG_WARN(TAG, "resolveProvider: configured provider '"
                          << configuredProvider
                          << "' is not registered, falling back to the default");
    }
    agent_engine::LLMProvider* def = manager->getDefaultProvider();
    if (def != nullptr) {
        LOG_INFO(TAG, "resolveProvider: resolved default provider");
    } else {
        LOG_WARN(TAG, "resolveProvider: no default provider available");
    }
    return def;
}

}  // namespace

ClawLLMNode::ClawLLMNode(std::string name, graphflow::core::EventBus* bus,
                         graphflow::core::Blackboard* blackboard,
                         std::shared_ptr<AgentRuntimeContext> context,
                         const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {
    LOG_INFO(TAG, "ClawLLMNode constructed: name='" << getName() << "'");
}

bool ClawLLMNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus. The upstream
    // PromptAssembly node packs its assembled PreparedPrompt into the
    // FlowToken's payload (payload->prompt) and advances the main flow; this
    // node pulls the prompt from the token's payload instead of the turn flow
    // context.
    const auto& edges = getSubEdges();
    LOG_INFO(TAG, "subscribeInputs: node '" << getName() << "' has "
                                                << edges.size()
                                                << " sub-edge(s)");
    for (const auto& edge : edges) {
        if (edge.dataType() == "FlowToken" && edge.condition().empty() &&
            edge.eventBus()) {
            LOG_INFO(TAG, "subscribeInputs: subscribed to FlowToken edge '"
                              << edge.name() << "'");
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& token) {
                    handleFlow(token);
                });
        } else {
            LOG_DEBUG(TAG, "subscribeInputs: skipping edge '"
                               << edge.name() << "' (dataType='"
                               << edge.dataType() << "', condition='"
                               << edge.condition() << "')");
        }
    }
    return true;
}

void ClawLLMNode::handleFlow(FlowToken& token) {
    LOG_INFO(TAG, "handleFlow: enter gen=" << token.generation);

    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        LOG_DEBUG(TAG, "handleFlow: ignoring stale generation "
                           << token.generation);
        return;
    }

    // The prepared prompt must arrive on the FlowToken's payload. If the
    // payload or its prompt slot is absent (e.g. PromptAssembly did not run or
    // sent a payload-less token), fail the turn rather than dispatch a
    // completion with no system prompt.
    if (!token.payload || !token.payload->prompt) {
        LOG_ERROR(TAG, "handleFlow: gen=" << token.generation
                                            << " prepared prompt is missing (payload="
                                            << (token.payload ? "present" : "null")
                                            << "), failing turn");
        publishFailure(
            AgentError{ErrorCode::InvalidConfiguration,
                       "prepared prompt is missing"},
            token.generation);
        return;
    }
    // Move the prompt out of the edge payload. The payload (a shared_ptr on
    // the FlowToken) goes out of scope after this handler returns, so no later
    // handler can re-consume a stale prompt — the inline .reset() of the old
    // turn-context design is no longer needed.
    PreparedPrompt prompt = std::move(*token.payload->prompt);
    LOG_INFO(TAG, "handleFlow: gen=" << token.generation
                                        << " prompt ready (useBlocks="
                                        << (prompt.useBlocks ? "true" : "false")
                                        << ", systemPrompt="
                                        << prompt.systemPrompt.size()
                                        << " bytes, blocks="
                                        << prompt.blocks.size() << ")");
    if (prompt.useBlocks) {
        for (std::size_t i = 0; i < prompt.blocks.size(); ++i) {
            LOG_DEBUG(TAG, "handleFlow: gen=" << token.generation
                                                << " system block[" << i
                                                << "] cache_control="
                                                << (prompt.blocks[i].cache_control
                                                        ? "on"
                                                        : "off")
                                                << " text="
                                                << truncateForLog(prompt.blocks[i].text));
        }
    } else {
        LOG_DEBUG(TAG, "handleFlow: gen=" << token.generation
                                            << " system prompt="
                                            << truncateForLog(prompt.systemPrompt));
    }

    // Resolve the claw LLM provider.
    auto& deps = dependencies();
    agent_engine::LLMProvider* provider = nullptr;
    if (!deps.llm) {
        LOG_ERROR(TAG, "handleFlow: gen=" << token.generation
                                            << " no LLM manager configured");
        publishFailure(
            AgentError{ErrorCode::InvalidConfiguration,
                       "no LLM manager configured"},
            token.generation);
        return;
    }
    provider = resolveProvider(deps.llm.get(), config().llm.provider);
    if (provider == nullptr) {
        LOG_ERROR(TAG, "handleFlow: gen=" << token.generation
                                            << " provider '"
                                            << config().llm.provider
                                            << "' not registered and no default provider");
        publishFailure(
            AgentError{ErrorCode::InvalidConfiguration,
                       "provider '" + config().llm.provider +
                           "' not registered and no default provider"},
            token.generation);
        return;
    }
    LOG_INFO(TAG, "handleFlow: gen=" << token.generation
                                        << " using provider '"
                                        << provider->getName()
                                        << "' (default model '"
                                        << provider->getDefaultModel() << "')");

    // Build the claw request payload.
    std::vector<agent_engine::Message> messages = session().messages;
    std::vector<agent_engine::ToolDefinition> tools =
        deps.tools ? deps.tools->toDefinitions()
                   : std::vector<agent_engine::ToolDefinition>{};

    LOG_INFO(TAG, "handleFlow: gen=" << token.generation
                                        << " dispatching with "
                                        << messages.size() << " message(s), "
                                        << tools.size() << " tool(s), streaming="
                                        << (config().llm.streaming ? "true" : "false"));
    for (std::size_t i = 0; i < tools.size(); ++i) {
        LOG_DEBUG(TAG, "handleFlow: gen=" << token.generation
                                            << " tool[" << i << "] '"
                                            << tools[i].name << "'");
    }
    if (!messages.empty()) {
        const auto& last = messages.back();
        LOG_DEBUG(TAG, "handleFlow: gen=" << token.generation
                                            << " last message role="
                                            << roleToString(last.role)
                                            << " content="
                                            << truncateForLog(last.content));
    }

    const std::uint64_t generation = token.generation;
    ClawLLMNode* self = this;
    auto streamedContentEmitted = std::make_shared<std::atomic_bool>(false);

    // Streaming callback: publishes a RequestProgress (content delta) per chunk
    // while the generation is still current and not cancelled. If the
    // generation went stale or was cancelled mid-stream, stop forwarding.
    auto streamCallback =
        [self, generation, streamedContentEmitted](
            const agent_engine::LLMProvider::StreamChunk& chunk) {
            if (!self->gate().isCurrent(generation) ||
                self->gate().isCancelled(generation)) {
                return;
            }
            if (chunk.content.empty()) {
                return;
            }
            RequestProgress progress;
            progress.requestId = generation;
            progress.category = ProgressCategory::Content;
            progress.text = chunk.content;
            progress.queryId = self->session().turn.queryId;
            streamedContentEmitted->store(true, std::memory_order_release);
            self->publishPublic(
                AgentWorkflowTopics::Progress,
                AgentEvent{std::move(progress)});
        };

    // Dispatch according to the prompt representation + streaming config.
    agent_engine::LLMProvider::Response response;
    agent_engine::LLMProvider::RequestContext requestContext;
    requestContext.request_id = generation;
    requestContext.is_cancelled = [self, generation]() {
        return self->gate().isCancelled(generation);
    };
    const auto t0 = std::chrono::steady_clock::now();
    if (prompt.useBlocks && config().llm.streaming) {
        LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                            << " dispatch -> chatStreamWithSystemBlocksAndContext");
        response = provider->chatStreamWithSystemBlocksAndContext(
            messages, streamCallback, prompt.blocks, tools, requestContext);
    } else if (prompt.useBlocks) {
        LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                            << " dispatch -> chatWithSystemBlocksAndContext");
        response = provider->chatWithSystemBlocksAndContext(
            messages, prompt.blocks, tools, requestContext);
    } else if (config().llm.streaming) {
        LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                            << " dispatch -> chatStreamWithContext");
        response = provider->chatStreamWithContext(
            messages, streamCallback, prompt.systemPrompt, tools,
            requestContext);
    } else {
        LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                            << " dispatch -> chatWithContext");
        response = provider->chatWithContext(
            messages, prompt.systemPrompt, tools, requestContext);
    }
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               std::chrono::steady_clock::now() - t0)
                               .count();
    LOG_INFO(TAG, "handleFlow: gen=" << generation
                                        << " provider call returned in "
                                        << elapsedMs << "ms (success="
                                        << (response.success ? "true" : "false")
                                        << ")");

    // Discard late results: if the generation is no longer current (a newer
    // turn started, or the turn was cancelled and a new one began), drop the
    // completion entirely.
    if (!gate().isCurrent(generation) || gate().isCancelled(generation)) {
        LOG_INFO(TAG, "handleFlow: gen=" << generation
                                            << " discarding late result (generation stale or cancelled)");
        return;
    }

    // Provider failure routes to the workflow failure node.
    if (!response.success) {
        LOG_ERROR(TAG, "handleFlow: gen=" << generation
                                            << " provider call failed: "
                                            << response.error_message);
        publishFailure(
            AgentError{ErrorCode::Transport, response.error_message},
            generation);
        return;
    }

    LOG_INFO(TAG, "handleFlow: gen=" << generation
                                        << " provider succeeded: finishReason='"
                                        << response.finish_reason
                                        << "', content=" << response.content.size()
                                        << " bytes, tool_calls="
                                        << response.tool_calls.size()
                                        << ", thinking=" << response.thinking.size()
                                        << " bytes, usage(p/c/t)="
                                        << response.token_usage.prompt_tokens
                                        << "/" << response.token_usage.completion_tokens
                                        << "/" << response.token_usage.total_tokens
                                        << ")");
    LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                            << " assistant content="
                                            << truncateForLog(response.content));
    for (std::size_t i = 0; i < response.tool_calls.size(); ++i) {
        const auto& tc = response.tool_calls[i];
        LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                            << " tool_call[" << i << "] name='"
                                            << tc.tool_name << "' id='"
                                            << tc.tool_call_id << "' input="
                                            << truncateForLog(tc.tool_input));
    }

    // Success: convert the claw Response to a workflow ChatCompletionResponse.
    // The response DTO now holds claw types directly, so the claw Response maps
    // one-for-one: an assistant text Message (carrying the content) plus one
    // assistant tool-call Message per tool call (content empty on the tool-call
    // entries), matching the claw one-tool-call-per-Message model.
    ChatCompletionResponse resp;
    resp.finishReason = response.finish_reason;
    resp.usage = response.token_usage;
    bool contentProgressEmitted =
        streamedContentEmitted->load(std::memory_order_acquire);

    if (response.tool_calls.empty()) {
        agent_engine::Message m;
        m.role = agent_engine::MessageRole::ASSISTANT;
        m.content = response.content;
        resp.messages.push_back(std::move(m));
    } else {
        bool first = true;
        for (const auto& tc : response.tool_calls) {
            agent_engine::Message m;
            m.role = agent_engine::MessageRole::ASSISTANT;
            m.content = first ? response.content : std::string{};
            m.tool_name = tc.tool_name;
            m.tool_input = tc.tool_input;
            m.tool_call_id = tc.tool_call_id;
            resp.messages.push_back(std::move(m));
            first = false;
        }
    }
    LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                        << " built " << resp.messages.size()
                                        << " completion message(s)");

    // Accumulate usage ONLY from the final response (not from stream chunks).
    // Dispatch no longer needs to accumulate this; the final provider usage is
    // captured here so FinalResponseNode can read it directly.
    session().turn.currentUsage.prompt_tokens += resp.usage.prompt_tokens;
    session().turn.currentUsage.completion_tokens += resp.usage.completion_tokens;
    session().turn.currentUsage.total_tokens += resp.usage.total_tokens;
    LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                        << " accumulated turn usage(p/c/t)="
                                        << session().turn.currentUsage.prompt_tokens
                                        << "/" << session().turn.currentUsage.completion_tokens
                                        << "/" << session().turn.currentUsage.total_tokens);

    // Emit non-streaming progress so subscribers observe the turn even when
    // config().llm.streaming is false (the streaming callback above already
    // publishes per-chunk Content). Thinking is a single shot of the full
    // reasoning (Anthropic fills response.thinking for extended-thinking
    // non-streaming calls; other providers leave it empty). Non-streaming
    // Content is the full assistant text in one delta — not incremental, but
    // it gives a non-streaming subscriber the same "turn produced this
    // content" view. (Streaming already emitted Content per chunk, so skip
    // the whole-content Content delta there to avoid a duplicate.)
    const bool streamed = config().llm.streaming;
    if (!response.thinking.empty()) {
        RequestProgress thinking;
        thinking.requestId = generation;
        thinking.category = ProgressCategory::Thinking;
        thinking.text = response.thinking;
        thinking.queryId = session().turn.queryId;
        publishPublic(AgentWorkflowTopics::Progress,
                      AgentEvent{std::move(thinking)});
        LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                            << " emitted Thinking progress ("
                                            << response.thinking.size()
                                            << " bytes)");
    }
    // When content and tool calls coexist, AssistantDispatchNode owns the
    // non-streaming progress publication. That keeps the semantic dispatch in
    // one place and lets it provide the same fallback for a streaming provider
    // that returned content without invoking the content callback.
    if (!streamed && !response.content.empty() &&
        response.tool_calls.empty()) {
        RequestProgress content;
        content.requestId = generation;
        content.category = ProgressCategory::Content;
        content.text = response.content;
        content.queryId = session().turn.queryId;
        publishPublic(AgentWorkflowTopics::Progress,
                      AgentEvent{std::move(content)});
        contentProgressEmitted = true;
        LOG_DEBUG(TAG, "handleFlow: gen=" << generation
                                            << " emitted non-streaming Content progress");
    }

    // Pack the completion into a FlowPayload and advance the main flow with a
    // FlowToken carrying the payload. AssistantDispatchNode pulls the
    // completion from the token's payload instead of the turn flow context.
    auto payload = std::make_shared<FlowPayload>();
    payload->completion = std::move(resp);
    payload->completionContentProgressEmitted = contentProgressEmitted;
    publishEdge<FlowToken>("FlowToken",
                           FlowToken{generation, std::move(payload)});
    LOG_INFO(TAG, "handleFlow: gen=" << generation
                                        << " advanced main flow with completion payload");
}

}  // namespace agent_engine
