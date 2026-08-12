#include "agent_engine/nodes/error_node.h"

#include <string>
#include <utility>

namespace agent_engine {

ErrorNode::ErrorNode(std::string name,
                     graphflow::core::EventBus* bus,
                     graphflow::core::Blackboard* blackboard,
                     std::shared_ptr<AgentRuntimeContext> context,
                     const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool ErrorNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus, filtered to the
    // "error" condition branch. Callers pack the terminal error into the
    // FlowToken's payload (payload->terminalError) and advance with a
    // condition="error" FlowToken; this node pulls the error from the token's
    // payload instead of the turn flow context.
    for (const auto& edge : getSubEdges()) {
        if (edge.dataType() == "FlowToken" &&
            edge.condition() == "error" && edge.eventBus()) {
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& token) {
                    handleError(token);
                });
        }
    }
    return true;
}

void ErrorNode::handleError(FlowToken& event) {
    // Process only the current active generation: a late failure for a stale
    // generation is discarded.
    if (!gate().isCurrent(event.generation)) {
        return;
    }

    // Pull the terminal error the caller packed into the FlowToken's payload
    // (optional-output semantics: a missing payload or slot leaves error empty).
    AgentError error;
    if (event.payload && event.payload->terminalError) {
        error = std::move(*event.payload->terminalError);
    }

    // Acquire terminal failure ownership FIRST. Select the terminal-failure
    // path: a Stopped error code consumes the stopped-failure token minted by
    // stopWithAdmission(); any other failure acquires normal failure
    // ownership. Only the owner rolls back and publishes.
    auto terminal = error.code == ErrorCode::Stopped
        ? gate().consumeStoppedFailure(event.generation)
        : gate().tryCompleteFailure(event.generation);
    if (!terminal.accepted()) {
        return;
    }

    // Roll back the current turn, discarding any messages added during the
    // failed/cancelled turn. After rollback the session is Idle.
    session().rollbackTurn();

    if (error.code == ErrorCode::Cancelled ||
        error.code == ErrorCode::Stopped) {
        publishPublic(
            AgentWorkflowTopics::RequestCancelled,
            AgentEvent{RequestCancelled{
                event.generation, error.code}});
    } else {
        publishPublic(
            AgentWorkflowTopics::RequestFailed,
            AgentEvent{RequestFailed{
                event.generation, std::move(error)}});
    }

    // Side edge: request a terminal transcript snapshot at failure so the
    // TranscriptPersistenceNode captures the failure state. Advances the
    // snapshot branch edge with a FlowToken carrying condition="snapshot".
    publishEdge<FlowToken>(
        "FlowToken", FlowToken{event.generation}, "snapshot");
}

}  // namespace agent_engine
