#ifndef AGENT_WORKFLOW_NODES_HISTORY_TRIM_NODE_H
#define AGENT_WORKFLOW_NODES_HISTORY_TRIM_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Trims the conversation history to honor config.history.maxRounds. On each
// FlowToken edge event (the initial pass arrives as a FlowToken from
// SkillDiscoveryNode; the loop-back arrives as a FlowToken from the
// tool-handling path after a tool round or ask_user answer — both now use the
// same "FlowToken" label):
//   - Rejects stale generations.
//   - Applies trimHistory() to session().messages: drops leading conversation
//     rounds until the count is within maxRounds, while NEVER splitting an
//     assistant tool-call message from its matching tool-result message (both
//     are retained or both dropped). The leading system message (role==SYSTEM)
//     is always preserved.
//   - Emits a FlowToken edge carrying the generation so AutoCompactNode can
//     continue the context-preparation chain.
//
// maxRounds <= 0 disables trimming (the messages vector is left unchanged and
// the FlowToken edge is still emitted).
class HistoryTrimNode : public AgentWorkflowNode {
public:
    HistoryTrimNode(std::string name, graphflow::core::EventBus* bus,
                    graphflow::core::Blackboard* blackboard,
                    std::shared_ptr<AgentRuntimeContext> context,
                    const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    // Single handler serving both the initial pass and the loop-back. The two
    // legacy handlers (handleFlowToken / handleFlowToken) collapsed
    // into this one once both input edges were rewired to the "FlowToken"
    // label, since the transformation and the re-emit are identical for both
    // paths.
    void handleFlow(FlowToken& token);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_HISTORY_TRIM_NODE_H
