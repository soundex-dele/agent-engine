#include "agent_engine/nodes/query_initialization_node.h"

#include <chrono>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "agent_engine/composition/agent_runtime_dependencies.h"  // complete type for dependencies().depth
#include "agent_engine/runtime/agent_id_generator.h"

namespace agent_engine {

QueryInitializationNode::QueryInitializationNode(
    std::string name,
    graphflow::core::EventBus* bus,
    graphflow::core::Blackboard* blackboard,
    std::shared_ptr<AgentRuntimeContext> context,
    const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool QueryInitializationNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus wired by the pipeline
    // builder. Find the matching subInfo by dataType label. The initial pass
    // arrives as a FlowToken from UserInputNode; the loop-back (if any) arrives
    // as a FlowToken from the tool-handling path. Both use the same "FlowToken"
    // label, so a single subscription suffices.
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

void QueryInitializationNode::handleFlow(FlowToken& token) {
    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        return;
    }

    // Initialize per-turn query metadata on the turn context.
    auto& turn = session().turn;

    // Tool-handling loop-backs may traverse this node again. Query metadata
    // and preload ToolCalls are strictly once per admitted user query.
    if (!turn.queryId.empty()) {
        publishEdge<FlowToken>("FlowToken", FlowToken{token.generation});
        return;
    }

    // Fresh query id for the originating user query.
    turn.queryId = AgentIdGenerator::generate();

    // Inherit chain id from any pre-set value (e.g. a parent agent that set it
    // via runtime options). For a top-level turn it is empty, so seed it with
    // the generated query id.
    if (turn.chainId.empty()) {
        turn.chainId = turn.queryId;
    }

    // Authoritative recursion depth comes from the runtime dependencies
    // (stamped at agent creation: 0 for top-level, parent+1 for children).
    // Copied onto the turn so downstream nodes see the correct depth. Never
    // trust model-supplied input.
    turn.depth = dependencies().depth;

    // Turn deadline derived from the top-level per-request timeout.
    turn.deadline = std::chrono::steady_clock::now()
                  + std::chrono::milliseconds(config().timeoutMs);

    // Mark the turn as started (reset() zeroed it).
    turn.turnCount = 1;

    // Preload configured and per-query skills through the standard Skill tool.
    // This produces the same assistant-tool-call + tool-result message pair
    // and the same public ToolStart/ToolEnd lifecycle as an LLM-issued call.
    std::vector<std::string> requestedSkills = config().skills.preload;
    for (const auto& name : turn.preloadedSkills) {
        if (std::find(requestedSkills.begin(), requestedSkills.end(), name) ==
            requestedSkills.end()) {
            requestedSkills.push_back(name);
        }
    }

    std::vector<std::string> missingSkills;
    if (config().skills.enabled && dependencies().tools &&
        dependencies().tools->hasTool("Skill")) {
        if (!requestedSkills.empty()) {
            if (turn.toolRoundCount + 1 > config().maxToolRounds) {
                publishFailure(
                    AgentError{ErrorCode::Tool, "tool_round_limit_exceeded", false},
                    token.generation);
                return;
            }
            ++turn.toolRoundCount;
        }
        for (const auto& name : requestedSkills) {
            const nlohmann::json input = {{"skill", name}};
            ToolCall call;
            call.tool_name = "Skill";
            call.tool_input = input.dump();
            call.tool_call_id = AgentIdGenerator::generate();

            publishPublic(
                AgentWorkflowTopics::ToolCallStarted,
                AgentEvent{ToolCallStarted{token.generation, call}});

            ToolExecutionContext executionContext;
            executionContext.request_id = token.generation;
            executionContext.is_cancelled = [this, generation = token.generation] {
                return !gate().isCurrent(generation);
            };
            auto result = dependencies().tools
                              ->execute("Skill", call.tool_input, executionContext)
                              .get();

            agent_engine::Message assistant(
                agent_engine::MessageRole::ASSISTANT, "");
            assistant.tool_call_id = call.tool_call_id;
            assistant.tool_name = call.tool_name;
            assistant.tool_input = call.tool_input;
            session().messages.push_back(std::move(assistant));

            nlohmann::json toolPayload;
            agent_engine::Message toolMessage(
                agent_engine::MessageRole::TOOL, "");
            toolMessage.tool_call_id = call.tool_call_id;
            toolMessage.tool_name = call.tool_name;
            if (!result.success) {
                missingSkills.push_back(name);
                toolPayload = {
                    {"ok", false},
                    {"error", result.error_message},
                };
                publishPublic(
                    AgentWorkflowTopics::ToolCallCompleted,
                    AgentEvent{ToolCallCompleted{
                        token.generation,
                        call,
                        ToolCallStatus::Failed,
                        nlohmann::json{},
                        AgentError{ErrorCode::Tool, result.error_message, false}}});
            } else {
                toolPayload = {
                    {"ok", true},
                    {"result", result.result},
                };
                turn.loadedSkills.push_back(name);
                turn.discoveredSkills.insert(name);
                publishPublic(
                    AgentWorkflowTopics::ToolCallCompleted,
                    AgentEvent{ToolCallCompleted{
                        token.generation,
                        call,
                        ToolCallStatus::Succeeded,
                        result.result,
                        std::nullopt}});
            }
            toolMessage.content = toolPayload.dump();
            session().messages.push_back(std::move(toolMessage));
        }
    } else {
        missingSkills = requestedSkills;
    }

    if (!requestedSkills.empty()) {
        nlohmann::json detail = {
            {"event", "skills_loaded"},
            {"skills", turn.loadedSkills},
            {"missing", missingSkills},
        };
        RequestProgress progress;
        progress.requestId = token.generation;
        progress.category = ProgressCategory::Skill;
        progress.text = detail.dump();
        progress.queryId = turn.queryId;
        publishPublic(AgentWorkflowTopics::Progress,
                      AgentEvent{std::move(progress)});
    }

    // Publish the unified main-flow advance edge so downstream nodes can
    // proceed. The FlowToken carries the originating generation.
    publishEdge<FlowToken>("FlowToken", FlowToken{token.generation});
}

}  // namespace agent_engine
