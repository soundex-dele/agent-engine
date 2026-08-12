#include "agent_engine/nodes/auto_compact_node.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "agent_engine/core/types.h"

namespace agent_engine {

namespace {

// The compact-boundary marker inserted between the kept-initial and
// kept-recent sections when compaction runs.
constexpr const char* kCompactBoundaryMarker =
    "[Context compacted: older messages summarized and removed.]";

// ----------------------------------------------------------------------------
// compactContext
// ----------------------------------------------------------------------------
//
// Returns a new vector that keeps:
//   - the first `keepInitial` messages (system + intro), and
//   - the last `keepRecent` messages,
// and inserts ONE compact-boundary SYSTEM message (content =
// kCompactBoundaryMarker) between the two kept sections.
//
// Edge cases (handled without producing an ill-formed history):
//   - keepInitial <= 0: keep no leading section (the boundary becomes the
//     first element).
//   - keepRecent <= 0: keep no trailing section (the boundary is the last
//     element).
//   - When the two ranges overlap or meet (keepInitial + keepRecent >=
//     messages.size()), the history is already small enough; return it
//     unchanged so callers can detect newCount == oldCount.
std::vector<agent_engine::Message> compactContext(
    std::vector<agent_engine::Message> messages, int keepInitial,
    int keepRecent) {
    const std::size_t n = messages.size();
    const std::size_t head = (keepInitial > 0)
        ? static_cast<std::size_t>(keepInitial)
        : 0;
    const std::size_t tail = (keepRecent > 0)
        ? static_cast<std::size_t>(keepRecent)
        : 0;

    // Nothing to compact if the kept ranges already cover (or exceed) the
    // full history. Returning the input unchanged lets the caller observe
    // newCount == oldCount and skip the FlowToken edge.
    if (head + tail >= n) {
        return messages;
    }

    using Msg = agent_engine::Message;
    std::vector<Msg> result;
    result.reserve(head + 1 + tail);

    // Kept-initial section.
    if (head > 0 && head <= n) {
        result.insert(result.end(), messages.begin(),
                      messages.begin() + static_cast<std::ptrdiff_t>(head));
    }

    // Compact-boundary system message.
    result.push_back(Msg(agent_engine::MessageRole::SYSTEM,
                         kCompactBoundaryMarker));

    // Kept-recent section (last `tail` messages).
    if (tail > 0 && tail <= n) {
        result.insert(result.end(),
                      messages.begin() + static_cast<std::ptrdiff_t>(n - tail),
                      messages.end());
    }
    return result;
}

}  // namespace

AutoCompactNode::AutoCompactNode(std::string name, graphflow::core::EventBus* bus,
                                 graphflow::core::Blackboard* blackboard,
                                 std::shared_ptr<AgentRuntimeContext> context,
                                 const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool AutoCompactNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus wired by the pipeline
    // builder. Find the matching subInfo by dataType label. The initial pass
    // arrives as a FlowToken from HistoryTrimNode.
    for (const auto& edge : getSubEdges()) {
        if (edge.dataType() == "FlowToken" && edge.condition().empty() &&
            edge.eventBus()) {
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& token) {
                    handleFlow(token);
                });
        }
    }
    return true;
}

void AutoCompactNode::handleFlow(FlowToken& token) {
    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        return;
    }

    const int trigger = config().history.compactTriggerRounds;
    const int turnCount = session().turn.turnCount;
    const std::size_t msgCount = session().messages.size();

    // Decide whether to compact: a positive turn count divisible by the
    // trigger, OR the message count exceeding 2 * the trigger.
    const bool byTurn = (turnCount > 0 && trigger > 0 &&
                         (turnCount % trigger) == 0);
    const bool bySize = (trigger > 0 &&
                         msgCount > static_cast<std::size_t>(2 * trigger));
    const bool shouldCompact = byTurn || bySize;

    std::size_t oldCount = msgCount;
    std::size_t newCount = msgCount;

    if (shouldCompact) {
        session().messages = compactContext(std::move(session().messages),
                                            config().history.keepInitial,
                                            config().history.keepRecent);
        newCount = session().messages.size();
    }

    // Always publish the FlowToken continuation edge (carrying the originating
    // generation). When no compaction ran, or compaction was a no-op (history
    // already small enough), newCount equals oldCount; the edge is still
    // published so FunctionResultClearingNode can continue the linear
    // context-preparation chain. Per the adopted topology, FlowToken is the
    // MAIN continuation edge from this node; FRC subscribes to it and emits
    // its own FlowToken.
    publishEdge<FlowToken>("FlowToken", FlowToken{token.generation});

    // Side edge: request a transcript snapshot after compaction so the
    // TranscriptPersistenceNode captures the compacted state (Task 11). Only
    // published when compaction actually ran (oldCount != newCount); when
    // compaction was a no-op the snapshot adds no new information. Replaces
    // the legacy condition="snapshot" FlowToken side edge with the unified
    // condition="snapshot" FlowToken typed branch event.
    if (shouldCompact && newCount != oldCount) {
        publishEdge<FlowToken>(
            "FlowToken", FlowToken{token.generation}, "snapshot");
    }
}

}  // namespace agent_engine
