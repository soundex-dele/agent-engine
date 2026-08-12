#ifndef AGENT_WORKFLOW_NODES_TRANSCRIPT_PERSISTENCE_NODE_H
#define AGENT_WORKFLOW_NODES_TRANSCRIPT_PERSISTENCE_NODE_H

#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Side-effect node that persists a transcript snapshot whenever an
// condition="snapshot" FlowToken flows past. This node does NOT advance the main path — it
// consumes the typed branch snapshot event purely for the side effect of
// writing the transcript to disk (via the TranscriptStore wired on
// dependencies().transcripts) and emits only an optional nonfatal
// condition="progress" FlowToken edge (a persistence warning on write failure).
//
// Behavior on condition="snapshot" FlowToken:
//   - Reject stale generations.
//   - If dependencies().transcripts is null (not wired until Task 12) -> no-op.
//   - Otherwise build a TranscriptSnapshot from the current session state and
//     call store->write(snapshot). A write failure is NONFATAL: it is surfaced
//     as a condition="progress" FlowToken edge (category "persistence") and never
//     routes to AgentErrorNode (the node contract is non-fallible).
//
// The node deliberately does NOT re-emit condition="snapshot" FlowToken; the event
// continues on the main path independently.
class TranscriptPersistenceNode : public AgentWorkflowNode {
public:
    TranscriptPersistenceNode(std::string name, graphflow::core::EventBus* bus,
                               graphflow::core::Blackboard* blackboard,
                               std::shared_ptr<AgentRuntimeContext> context,
                               const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleSnapshot(FlowToken& event);
    void publishProgress(std::string category, std::string text,
                         std::uint64_t generation);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_TRANSCRIPT_PERSISTENCE_NODE_H
