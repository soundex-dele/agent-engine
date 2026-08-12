#ifndef AGENT_WORKFLOW_NODES_FINAL_RESPONSE_NODE_H
#define AGENT_WORKFLOW_NODES_FINAL_RESPONSE_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// The terminal success node. Consumes the condition="final" FlowToken
// (carrying the final response content) from AssistantDispatchNode. Acquires
// terminal success ownership from the gate (Running -> Idle) BEFORE mutating
// the session or publishing: a concurrent cancel that already moved the gate
// to Cancelling makes tryCompleteSuccess fail, so no success is published and
// the ErrorNode handles the failure path.
//
// Only the owner of the terminal success transition commits the turn (keeping
// the messages added during it), publishes the final assistant text as
// RequestProgress(Content), then publishes RequestCompleted carrying the
// terminal result and accumulated token usage. UI clients therefore render the
// progress event and treat completion as lifecycle-only.
//
// Token usage is captured BEFORE commitTurn() because commitTurn() resets the
// turn context (zeroing currentUsage). The published usage reflects the full
// turn's token cost.
//
// After the public completion the node emits an condition="snapshot" FlowToken side edge
// so TranscriptPersistenceNode captures the final transcript state.
class FinalResponseNode : public AgentWorkflowNode {
public:
    FinalResponseNode(std::string name, graphflow::core::EventBus* bus,
                      graphflow::core::Blackboard* blackboard,
                      std::shared_ptr<AgentRuntimeContext> context,
                      const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleFinalResponse(FlowToken& event);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_FINAL_RESPONSE_NODE_H
