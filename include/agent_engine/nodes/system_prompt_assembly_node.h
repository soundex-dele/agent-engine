#ifndef AGENT_WORKFLOW_NODES_SYSTEM_PROMPT_ASSEMBLY_NODE_H
#define AGENT_WORKFLOW_NODES_SYSTEM_PROMPT_ASSEMBLY_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Assembles the system prompt from the configured sections once the upstream
// maintenance chain (ending at FunctionResultClearingNode) has advanced the
// flow via a FlowToken edge. On each FlowToken:
//   - Rejects stale generations (gate().isCurrent(token.generation)).
//   - Builds the prompt sections in a confirmed stable order:
//       1. Intro/system     <- config().systemInstruction        (global cache)
//       2. Task/custom      <- config().customSystemPrompt        (global cache)
//       3. Append           <- config().appendSystemPrompt        (no cache)
//       4. Memory mechanics <- config().memoryMechanicsPrompt     (no cache)
//       5. Environment      <- a small static environment block    (no cache)
//       6. Tool guidance    <- registered tool set (org cache)    (skip if none)
//       7. Skills           <- discovered skill names (no cache)  (skip if none)
//       8. FRC guidance     <- short note if history.frcEnabled   (no cache)
//     Empty sections are skipped. This node does NOT touch the gate beyond the
//     stale-generation check, and does NOT mutate session().messages.
//   - Decides representation: if config().llm.promptCaching is true it sets
//     useBlocks=true and populates `blocks` (each non-empty section becomes a
//     SystemPromptBlock with the cache control noted above); otherwise it
//     concatenates the non-empty section texts with "\n\n" separators into
//     `systemPrompt` and sets useBlocks=false.
//   - Packs the assembled PreparedPrompt into a FlowPayload and emits a
//     FlowToken carrying it (payload->prompt), so ClawLLM pulls the prompt
//     from the token instead of the turn flow context.
class SystemPromptAssemblyNode : public AgentWorkflowNode {
public:
    SystemPromptAssemblyNode(std::string name, graphflow::core::EventBus* bus,
                             graphflow::core::Blackboard* blackboard,
                             std::shared_ptr<AgentRuntimeContext> context,
                             const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleFlow(FlowToken& token);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_SYSTEM_PROMPT_ASSEMBLY_NODE_H
