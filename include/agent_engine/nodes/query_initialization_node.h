#ifndef AGENT_WORKFLOW_NODES_QUERY_INITIALIZATION_NODE_H
#define AGENT_WORKFLOW_NODES_QUERY_INITIALIZATION_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Initializes per-turn query metadata (queryId, chainId, depth, deadline,
// turnCount) on the turn context after the user input has been admitted. It
// also executes configured/per-query preloads through the standard Skill tool,
// committing assistant tool-call + tool-result messages and publishing the
// normal ToolStart/ToolEnd lifecycle before downstream nodes proceed. It does
// NOT touch the gate (the gate already transitioned to Running in
// UserInputNode::handleSubmit via beginTurn()).
//
// Subscribes to the "FlowToken" label on its input edge (the initial pass
// comes in as a FlowToken from UserInputNode). The handler parameter is a
// FlowToken& carrying the originating generation.
class QueryInitializationNode : public AgentWorkflowNode {
public:
    QueryInitializationNode(std::string name, graphflow::core::EventBus* bus,
                            graphflow::core::Blackboard* blackboard,
                            std::shared_ptr<AgentRuntimeContext> context,
                            const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleFlow(FlowToken& token);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_QUERY_INITIALIZATION_NODE_H
