#ifndef AGENT_WORKFLOW_NODES_ASSISTANT_DISPATCH_NODE_H
#define AGENT_WORKFLOW_NODES_ASSISTANT_DISPATCH_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Inspects a decoded chat completion and routes it. On a FlowToken it pulls
// the ChatCompletionResponse from the token's payload (payload->completion),
// moving it out.
//   1. Append the assistant message(s) to session.messages. The
//      ChatCompletionResponse carries claw Messages directly (one assistant
//      text Message + one per tool call), so push them verbatim — no adapter
//      conversion.
//   2. Do NOT accumulate token usage here: ClawLLM already accumulated the
//      final provider usage into session.turn.currentUsage, and FinalResponseNode
//      reads it directly.
//   3. For content + tool calls, if the text has not already been emitted by
//      streaming, publish it as RequestProgress(Content) before entering the
//      tool branch. Final no-tool content is published by FinalResponseNode.
//   4. If the message carries no tool calls, pack the content into a FlowPayload
//      and emit a condition="final" FlowToken carrying it, then return.
//   5. Otherwise pack the COMPLETE model-ordered tool-call list into a
//      FlowPayload and emit a FlowToken carrying it. The unified
//      AgentToolHandlingNode consumes that FlowToken, pulls the tool calls from
//      the token's payload, and owns permissions, execution, ask_user barriers,
//      resume/cancel, result insertion, and history loop-back.
//      Dispatch never partitions or executes tools.
class AssistantDispatchNode : public AgentWorkflowNode {
public:
    AssistantDispatchNode(std::string name, graphflow::core::EventBus* bus,
                          graphflow::core::Blackboard* blackboard,
                          std::shared_ptr<AgentRuntimeContext> context,
                          const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleFlow(FlowToken& token);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_ASSISTANT_DISPATCH_NODE_H
