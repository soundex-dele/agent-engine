#ifndef AGENT_WORKFLOW_NODES_ERROR_NODE_H
#define AGENT_WORKFLOW_NODES_ERROR_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// The terminal failure node. Consumes the typed branch event condition="error" FlowToken (via publishFailure)
// (carrying the AgentError payload) routed by upstream nodes via
// publishFailure(). Processes only the current active generation: acquires
// terminal failure ownership from the gate FIRST (normal failure via
// tryCompleteFailure, or stopped failure via consumeStoppedFailure when the
// error code is Stopped), and only then rolls back the turn and publishes
// exactly one RequestFailed.
//
// Exactly-once is enforced by the gate: a second failure for the same
// generation finds the terminal outcome already consumed and is suppressed.
//
// After the public failure the node emits an condition="snapshot" FlowToken side edge so
// TranscriptPersistenceNode captures the failure transcript state.
class ErrorNode : public AgentWorkflowNode {
public:
    ErrorNode(std::string name, graphflow::core::EventBus* bus,
              graphflow::core::Blackboard* blackboard,
              std::shared_ptr<AgentRuntimeContext> context,
              const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleError(FlowToken& event);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_ERROR_NODE_H
