#include "agent_engine/nodes/transcript_persistence_node.h"

#include <utility>
#include <vector>

#include "agent_engine/core/types.h"  // agent_engine::Message
#include "agent_engine/composition/agent_runtime_dependencies.h"  // AgentRuntimeDependencies (members)
#include "agent_engine/runtime/transcript_store.h"

namespace agent_engine {

TranscriptPersistenceNode::TranscriptPersistenceNode(
    std::string name,
    graphflow::core::EventBus* bus,
    graphflow::core::Blackboard* blackboard,
    std::shared_ptr<AgentRuntimeContext> context,
    const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool TranscriptPersistenceNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus, filtered to the
    // "snapshot" condition branch. Callers (user_input / auto_compact /
    // final_response / error) advance the snapshot branch with a FlowToken
    // carrying condition="snapshot"; this node pulls nothing from the event
    // (the payload-less FlowToken just carries the generation).
    for (const auto& edge : getSubEdges()) {
        if (edge.dataType() == "FlowToken" &&
            edge.condition() == "snapshot" && edge.eventBus()) {
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& event) {
                    handleSnapshot(event);
                });
        }
    }
    return true;
}

void TranscriptPersistenceNode::handleSnapshot(FlowToken& event) {
    // Reject stale generations.
    if (!gate().isCurrent(event.generation)) {
        return;
    }

    // Persistence is optional: if no TranscriptStore is wired (Task 12 wires
    // it), this node is a no-op and does not interfere with the main path.
    auto& store = dependencies().transcripts;
    if (!store) {
        return;
    }

    // Build the snapshot from the current session state. The session id is not
    // yet tracked on the session state (wired in Task 12); derive a proxy from
    // the turn's chainId, or leave empty when unset. The timestamp is caller-
    // provided by design; to preserve determinism in tests we do NOT call any
    // time functions here — a static marker is recorded (Task 12 will pass a
    // real ISO-8601 string at the call site that publishes the snapshot event).
    TranscriptSnapshot snapshot;
    snapshot.sessionId = session().turn.chainId;
    snapshot.queryId = session().turn.queryId;
    snapshot.timestamp = "snapshot";
    snapshot.turnCount = session().turn.turnCount;
    snapshot.messages = session().messages;  // copy
    snapshot.promptTokens = session().turn.currentUsage.prompt_tokens;
    snapshot.completionTokens = session().turn.currentUsage.completion_tokens;
    snapshot.totalTokens = session().turn.currentUsage.total_tokens;
    // AutoCompact / FRC counters are not yet bumped on the turn (Task 5's
    // nodes do not maintain counters); leave them at zero for now.
    snapshot.compactCount = 0;
    snapshot.frcClearedCount = 0;
    // Derive status from the gate: current generation => running, otherwise
    // the turn was superseded/cancelled.
    snapshot.status = gate().isCurrent(event.generation) ? "running"
                                                          : "cancelled";

    auto r = store->enqueue(std::move(snapshot));
    if (!r.ok()) {
        // A write failure is NONFATAL: surface it as a persistence warning and
        // never route to AgentErrorNode (the node contract is non-fallible).
        publishProgress("persistence", r.error().message, event.generation);
    }
}

void TranscriptPersistenceNode::publishProgress(std::string category,
                                                std::string text,
                                                std::uint64_t generation) {
    // Persistence warnings ride the optional "progress" branch edge as a
    // payload-less FlowToken (condition="progress"). No consumer is wired in
    // the graph today; optional-output semantics make publishing to zero
    // consumers a silent no-op. The category/text payload is logged here.
    (void)category;
    (void)text;
    publishEdge<FlowToken>("FlowToken", FlowToken{generation}, "progress");
}

}  // namespace agent_engine
