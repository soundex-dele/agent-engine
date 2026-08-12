#ifndef AGENT_WORKFLOW_NODES_CLAW_LLM_NODE_H
#define AGENT_WORKFLOW_NODES_CLAW_LLM_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Invokes a Claw LLM provider (via the injected claw LLMManager) to serve a
// chat completion. On a FlowToken it pulls the PreparedPrompt from the
// token's payload (payload->prompt), moving it out. It builds the claw message
// history + tool definitions from the claw ToolManager, dispatches the
// appropriate provider call (streaming vs non-streaming, system blocks vs flat
// prompt), and on success packs the converted ChatCompletionResponse into a
// FlowPayload and advances the main flow with a FlowToken carrying it
// (payload->completion). During streaming it publishes RequestProgress
// (content deltas) on the public workflow.progress topic. On provider failure
// (or a stale/cancelled generation) it routes to condition="error" via
// publishFailure() (or discards late results, respectively). If the prompt
// slot is absent when the FlowToken arrives it fails the turn with an
// InvalidConfiguration error.
//
// This node is the sole LLM node in the graph; it drives a turn through the
// configured LLMManager provider and routes the result downstream.
class ClawLLMNode : public AgentWorkflowNode {
public:
    ClawLLMNode(std::string name, graphflow::core::EventBus* bus,
                graphflow::core::Blackboard* blackboard,
                std::shared_ptr<AgentRuntimeContext> context,
                const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleFlow(FlowToken& token);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_CLAW_LLM_NODE_H
