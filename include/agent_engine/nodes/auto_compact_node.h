#ifndef AGENT_WORKFLOW_NODES_AUTO_COMPACT_NODE_H
#define AGENT_WORKFLOW_NODES_AUTO_COMPACT_NODE_H

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Compacts the conversation context when it grows large. On each FlowToken
// edge event:
//   - Rejects stale generations.
//   - Triggers compaction when EITHER the positive turn count
//     (session().turn.turnCount) is divisible by
//     config().history.compactTriggerRounds OR the message count exceeds
//     2 * compactTriggerRounds.
//   - When triggering, applies compactContext(): keeps the first
//     config().history.keepInitial messages (system + intro), keeps the last
//     config().history.keepRecent messages, and inserts ONE compact-boundary
//     system message between the two sections.
//   - Always emits a FlowToken continuation edge carrying the originating
//     generation, so FunctionResultClearingNode can continue the chain
//     regardless of whether compaction ran.
//   - When compaction actually ran (oldCount != newCount), additionally emits
//     an condition="snapshot" FlowToken side edge (replacing the legacy
//     condition="snapshot" FlowToken side edge) so the
//     TranscriptPersistenceNode captures the compacted state.
//
// Per the topology decision: FlowToken is the MAIN continuation edge (always
// published). The condition="snapshot" FlowToken doubles as the informational signal
// consumed by the persistence node in a later task.
class AutoCompactNode : public AgentWorkflowNode {
public:
    AutoCompactNode(std::string name, graphflow::core::EventBus* bus,
                    graphflow::core::Blackboard* blackboard,
                    std::shared_ptr<AgentRuntimeContext> context,
                    const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleFlow(FlowToken& token);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_AUTO_COMPACT_NODE_H
