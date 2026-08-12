#ifndef AGENT_WORKFLOW_NODES_FUNCTION_RESULT_CLEARING_NODE_H
#define AGENT_WORKFLOW_NODES_FUNCTION_RESULT_CLEARING_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Clears old tool-result content from the conversation history. On each
// FlowToken edge event (the continuation edge from AutoCompactNode):
//   - Rejects stale generations.
//   - Applies clearOldFunctionResults(): for tool-RESULT messages
//     (role==TOOL with a non-empty tool_call_id), replaces the content of
//     all but the most recent `config().history.frcKeepRecent` tool results
//     with the marker "[Old tool result content cleared]", while preserving
//     every tool_call_id (so call/result structural links stay intact).
//     Assistant tool-call messages are left untouched.
//   - Emits a FlowToken edge carrying the generation, signaling that the
//     context is fully prepared for prompt assembly.
//
// The clearing is idempotent (clearing an already-cleared result is a no-op),
// so a future re-subscription on multiple edges would not double-process.
class FunctionResultClearingNode : public AgentWorkflowNode {
public:
    FunctionResultClearingNode(std::string name, graphflow::core::EventBus* bus,
                               graphflow::core::Blackboard* blackboard,
                               std::shared_ptr<AgentRuntimeContext> context,
                               const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleFlow(FlowToken& token);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_FUNCTION_RESULT_CLEARING_NODE_H
