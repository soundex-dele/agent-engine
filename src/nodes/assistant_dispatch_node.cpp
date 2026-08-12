#include "agent_engine/nodes/assistant_dispatch_node.h"

#include <string>
#include <utility>
#include <vector>

namespace agent_engine {

AssistantDispatchNode::AssistantDispatchNode(std::string name,
                                             graphflow::core::EventBus* bus,
                                             graphflow::core::Blackboard* blackboard,
                                             std::shared_ptr<AgentRuntimeContext> context,
                                             const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool AssistantDispatchNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus. The upstream ClawLLM
    // node packs its decoded ChatCompletionResponse into the FlowToken's
    // payload (payload->completion) and advances the main flow; this node
    // pulls the completion from the token's payload instead of the turn flow
    // context.
    for (const auto& edge : getSubEdges()) {
        if (edge.dataType() == "FlowToken" && edge.condition().empty() &&
            edge.eventBus()) {
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& token) {
                    handleFlow(token);
                });
        }
    }
    return true;
}

void AssistantDispatchNode::handleFlow(FlowToken& token) {
    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        return;
    }

    // The decoded completion must arrive on the FlowToken's payload. If the
    // payload or its completion slot is absent (e.g. ClawLLM sent a
    // payload-less token), fail the turn rather than dispatch an empty
    // completion.
    if (!token.payload || !token.payload->completion) {
        publishFailure(
            AgentError{ErrorCode::InvalidConfiguration,
                       "completion is missing"},
            token.generation);
        return;
    }
    // Move the completion out of the edge payload. The payload goes out of
    // scope after this handler returns, so no later handler can re-consume a
    // stale completion — the inline .reset() of the old turn-context design is
    // no longer needed.
    const bool contentProgressEmitted =
        token.payload->completionContentProgressEmitted;
    ChatCompletionResponse response = std::move(*token.payload->completion);

    // Capture routing inputs before moving response.messages into the session.
    const bool hasToolCalls = response.hasToolCalls();
    const std::string assistantContent = response.assistantContent();

    // 1. Append the assistant message(s) to the conversation history. The
    //    ChatCompletionResponse now carries claw Messages directly (one
    //    assistant text Message + one per tool call), so push them verbatim — no
    //    adapter conversion.
    //
    //   *IMPORTANT*: extract the final content / tool calls from `response`
    //    BEFORE moving its messages into the session below — moving empties the
    //    elements and leaves assistantContent()/tool-call extraction reading
    //    moved-from shells. The append happens inside each branch, after the
    //    payload is built.

    // 2. (Removed) Token usage is NO LONGER accumulated here. ClawLLM already
    //    accumulated the final provider usage into session().turn.currentUsage,
    //    and FinalResponseNode reads it directly. Re-accumulating here would
    //    double-count the turn's tokens.

    // 3. Surface mixed assistant text before entering the tool branch. Final
    //    no-tool content is emitted by FinalResponseNode immediately before
    //    RequestCompleted, making completion a lifecycle-only event for UIs.
    if (hasToolCalls && !assistantContent.empty() && !contentProgressEmitted) {
        RequestProgress content;
        content.requestId = token.generation;
        content.category = ProgressCategory::Content;
        content.text = assistantContent;
        content.queryId = session().turn.queryId;
        publishPublic(AgentWorkflowTopics::Progress,
                      AgentEvent{std::move(content)});
    }

    // 4. If the assistant message carries no tool calls, this is the final
    //    response for the turn: pack the content into a FlowPayload and
    //    advance the final branch edge with a FlowToken carrying
    //    condition="final". FinalResponseNode pulls the content from the
    //    token's payload instead of the turn flow context.
    if (!hasToolCalls) {
        auto payload = std::make_shared<FlowPayload>();
        payload->finalContent = assistantContent;
        for (auto& m : response.messages) {
            session().messages.push_back(std::move(m));
        }
        publishEdge<FlowToken>("FlowToken",
                               FlowToken{token.generation, std::move(payload)},
                               "final");
        return;
    }

    // 5. Extract the complete, model-ordered tool-call list from the assistant
    //    Messages, pack it into a FlowPayload, and advance the main flow with a
    //    FlowToken carrying the payload. The unified AgentToolHandlingNode owns
    //    permission, execution, ask_user barriers, resume/cancel, result
    //    insertion, and the history loop-back; it pulls the tool calls from the
    //    token's payload instead of the turn flow context.
    //    Dispatch never partitions, executes, or reorders tool calls.
    std::vector<agent_engine::ToolCall> toolCalls;
    toolCalls.reserve(response.messages.size());
    for (const auto& m : response.messages) {
        if (m.role == agent_engine::MessageRole::ASSISTANT &&
            !m.tool_name.empty()) {
            toolCalls.push_back(agent_engine::ToolCall{
                m.tool_name, m.tool_input, m.tool_call_id});
        }
    }
    for (auto& m : response.messages) {
        session().messages.push_back(std::move(m));
    }
    auto payload = std::make_shared<FlowPayload>();
    payload->toolCalls = std::move(toolCalls);
    publishAsync<FlowToken>(
        FlowToken{token.generation, std::move(payload)});
}

}  // namespace agent_engine
