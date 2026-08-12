#include "agent_engine/nodes/agent_workflow_node.h"

#include <utility>

#include "utils/logger.h"

namespace agent_engine {

static const std::string TAG = "AgentWorkflowNode";

AgentWorkflowNode::AgentWorkflowNode(std::string name,
                                     graphflow::core::EventBus* bus,
                                     graphflow::core::Blackboard* blackboard,
                                     std::shared_ptr<AgentRuntimeContext> context)
    : graphflow::core::GraphNode(name, bus, blackboard),
      m_context(std::move(context)) {}

void AgentWorkflowNode::publishPublic(std::string_view topic,
                                      AgentEvent event) {
    if (m_eventBus == nullptr) {
        LOG_ERROR(TAG, "publishPublic: main EventBus is null");
        return;
    }
    m_eventBus->publish<WorkflowPublicEvent>(
        std::string(topic), WorkflowPublicEvent{std::move(event)});
}

void AgentWorkflowNode::publishFailure(AgentError error,
                                       std::uint64_t generation) {
    // Pack the terminal error into a FlowPayload and advance the error branch
    // edge with a FlowToken carrying condition="error". ErrorNode pulls the
    // error from the token's payload instead of the turn flow context.
    auto payload = std::make_shared<FlowPayload>();
    payload->terminalError = std::move(error);
    publishEdge<FlowToken>("FlowToken",
                           FlowToken{generation, std::move(payload)},
                           "error");
}

bool AgentWorkflowNode::doInit() {
    if (m_eventBus == nullptr) {
        LOG_ERROR(TAG, "init: EventBus is null");
        return false;
    }
    if (m_blackboard == nullptr) {
        LOG_ERROR(TAG, "init: Blackboard is null");
        return false;
    }
    if (m_context == nullptr) {
        LOG_ERROR(TAG, "init: AgentRuntimeContext is null");
        return false;
    }
    if (!subscribeInputs()) {
        LOG_ERROR(TAG, "init: subscribeInputs() failed for node '"
                           << getName() << "'");
        return false;
    }
    m_subscribed = true;
    return true;
}

bool AgentWorkflowNode::doStart() { return true; }

void AgentWorkflowNode::doStop() {}

void AgentWorkflowNode::doRelease() {
    // Subscriptions live on per-edge EventBuses owned by the GraphPath; the
    // path's doRelease closes+drains those buses. Nothing to do here.
    m_subscribed = false;
}

std::shared_ptr<AgentRuntimeContext> requireAgentRuntimeContext(
    const graphflow::engine::NodeConfig& config) {
    auto context = std::dynamic_pointer_cast<AgentRuntimeContext>(
        config.runtimeContext);
    if (!context) {
        throw AgentWorkflowException(
            "agent node '" + config.nodeName +
                "' requires AgentRuntimeContext",
            ErrorCode::InvalidConfiguration);
    }
    return context;
}

}  // namespace agent_engine
