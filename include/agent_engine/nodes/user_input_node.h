#ifndef AGENT_WORKFLOW_NODES_USER_INPUT_NODE_H
#define AGENT_WORKFLOW_NODES_USER_INPUT_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Entry point of the request path. Subscribes to SubmitRequested on the main
// bus (topic agent.submit). On receipt it begins a turn, publishes the public
// RequestStarted event, appends the user message to the session history, and
// emits the unified main-flow advance FlowToken edge (carrying the
// originating generation) plus an condition="snapshot" FlowToken side edge requesting an
// initial transcript snapshot of the pre-loop state.
class UserInputNode : public AgentWorkflowNode {
public:
    UserInputNode(std::string name, graphflow::core::EventBus* bus,
                  graphflow::core::Blackboard* blackboard,
                  std::shared_ptr<AgentRuntimeContext> context,
                  const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleSubmit(SubmitRequested& event);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_USER_INPUT_NODE_H
