#include "agent_engine/nodes/final_response_node.h"

#include <string>
#include <utility>

namespace agent_engine {

FinalResponseNode::FinalResponseNode(std::string name,
                                    graphflow::core::EventBus* bus,
                                    graphflow::core::Blackboard* blackboard,
                                    std::shared_ptr<AgentRuntimeContext> context,
                                    const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool FinalResponseNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus, filtered to the
    // "final" condition branch. The upstream AssistantDispatchNode packs the
    // final content into the FlowToken's payload (payload->finalContent) and
    // advances with a condition="final" FlowToken; this node pulls the content
    // from the token's payload instead of the turn flow context.
    for (const auto& edge : getSubEdges()) {
        if (edge.dataType() == "FlowToken" &&
            edge.condition() == "final" && edge.eventBus()) {
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& token) {
                    handleFinalResponse(token);
                });
        }
    }
    return true;
}

void FinalResponseNode::handleFinalResponse(FlowToken& event) {
    // Reject stale generations.
    if (!gate().isCurrent(event.generation)) {
        return;
    }

    // Acquire terminal success ownership FIRST. Only the owner commits the
    // session and publishes the terminal public event. A concurrent cancel that
    // already owns the generation makes this fail -> no success published.
    auto terminal = gate().tryCompleteSuccess(event.generation);
    if (!terminal.accepted()) {
        return;
    }

    // Pull the final content the upstream dispatch packed into the FlowToken's
    // payload (optional-output semantics: a missing payload or slot is a
    // no-op, content stays empty).
    std::string content;
    if (event.payload && event.payload->finalContent) {
        content = std::move(*event.payload->finalContent);
    }

    // Capture the turn's accumulated usage BEFORE commitTurn() resets the
    // turn context (which zeros currentUsage).
    TokenUsage usage = session().turn.currentUsage;
    const std::string queryId = session().turn.queryId;

    // Commit the turn, keeping any messages added during it.
    session().commitTurn();

    // Visible assistant text is always a Content progress event. Completion
    // remains available to runtime consumers as the terminal result, but UI
    // clients can ignore it without losing the final response body.
    if (!content.empty()) {
        RequestProgress progress;
        progress.requestId = event.generation;
        progress.category = ProgressCategory::Content;
        progress.text = content;
        progress.queryId = queryId;
        publishPublic(AgentWorkflowTopics::Progress,
                      AgentEvent{std::move(progress)});
    }

    publishPublic(AgentWorkflowTopics::RequestCompleted,
                  AgentEvent{RequestCompleted{
                      event.generation, std::move(content), usage}});

    // Side edge: request a terminal transcript snapshot at success so the
    // TranscriptPersistenceNode captures the final state. Advances the
    // snapshot branch edge with a FlowToken carrying condition="snapshot".
    publishEdge<FlowToken>(
        "FlowToken", FlowToken{event.generation}, "snapshot");
}

}  // namespace agent_engine
