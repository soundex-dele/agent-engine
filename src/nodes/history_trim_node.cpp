#include "agent_engine/nodes/history_trim_node.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "agent_engine/core/types.h"

namespace agent_engine {

namespace {

// ----------------------------------------------------------------------------
// trimHistory
// ----------------------------------------------------------------------------
//
// Trims `messages` so the number of conversation rounds does not exceed
// `maxRounds`. A "round" is a user message followed by the assistant
// response(s) and their tool results. The leading system message
// (role==SYSTEM) at index 0 is always preserved and does not itself start a
// counted round (it is a preamble).
//
// INVARIANT (load-bearing): an assistant message that carries a tool call
// (role==ASSISTANT with a non-empty tool_call_id/tool_name) and its matching
// tool-result message (role==TOOL with the same tool_call_id) are BOTH
// retained or BOTH dropped. The trim boundary is therefore advanced past any
// round that participates in a tool-call/result pair straddling the boundary.
//
// maxRounds <= 0 disables trimming: the input vector is returned unchanged.
std::vector<agent_engine::Message> trimHistory(
    std::vector<agent_engine::Message> messages, int maxRounds) {
    if (maxRounds <= 0 || messages.empty()) {
        return messages;
    }

    using Msg = agent_engine::Message;
    const std::size_t n = messages.size();

    // An assistant message is a tool-call carrier when it has a tool_call_id.
    // A tool result is a TOOL-role message with a non-empty tool_call_id.
    auto isToolCall = [](const Msg& m) {
        return m.role == agent_engine::MessageRole::ASSISTANT &&
               !m.tool_call_id.empty();
    };
    auto isToolResult = [](const Msg& m) {
        return m.role == agent_engine::MessageRole::TOOL &&
               !m.tool_call_id.empty();
    };

    // Mark which indices are tool results (so we can detect straddling pairs).
    // We don't need the actual content mapping — only whether a given leading
    // slice contains a tool result whose matching assistant call survives, or a
    // tool call whose matching result is dropped. The simplest correct check:
    // for each tool_call_id present anywhere in the vector, if the assistant
    // call and the result land on opposite sides of the boundary, advance the
    // boundary past the result.
    //
    // Approach: compute the "keep-from" index by counting rounds from the
    // front, then for every straddling tool_call_id move keepFrom forward past
    // the later of the two messages.

    // Step 1: find round-start indices. The first message is a preamble if it
    // is SYSTEM; a round starts at each USER message. We count rounds among
    // non-preamble messages.
    std::size_t preamble = 0;
    if (messages.front().role == agent_engine::MessageRole::SYSTEM) {
        preamble = 1;
    }

    // Collect the start index of each round (USER messages at or after
    // `preamble`). The messages from `preamble` up to the first USER message
    // (if any) are treated as part of the preamble's continuation and kept.
    std::vector<std::size_t> roundStarts;
    for (std::size_t i = preamble; i < n; ++i) {
        if (messages[i].role == agent_engine::MessageRole::USER) {
            roundStarts.push_back(i);
        }
    }

    // If there are at most maxRounds rounds, nothing to drop.
    if (static_cast<int>(roundStarts.size()) <= maxRounds) {
        return messages;
    }

    // Number of leading rounds to drop so that the remaining count is exactly
    // maxRounds. keepFrom is the index of the first retained round (i.e. the
    // (dropCount+1)-th USER message). Everything before it is dropped EXCEPT
    // the preamble.
    const std::size_t dropCount = roundStarts.size() - static_cast<std::size_t>(maxRounds);
    std::size_t keepFrom = (dropCount < roundStarts.size())
        ? roundStarts[dropCount]
        : n;

    // Step 2: enforce the tool-call/result grouping invariant. For every
    // tool_call_id, if the assistant call is at index < keepFrom and the
    // matching tool result is at index >= keepFrom, or vice versa, advance
    // keepFrom past the later of the two (so both stay on the keep side).
    // We iterate over all messages: build a map from tool_call_id to
    // (callIndex, resultIndex) where either may be absent.
    // To keep this O(n) and dependency-free, do a two-pass scan per call is
    // acceptable here (history sizes are modest).
    bool advanced = true;
    while (advanced) {
        advanced = false;
        // First, gather all tool_call_ids referenced on the drop side.
        for (std::size_t i = preamble; i < keepFrom; ++i) {
            const auto& m = messages[i];
            if (m.tool_call_id.empty()) {
                continue;
            }
            // Look for a counterpart (call<->result) at index >= keepFrom.
            for (std::size_t j = keepFrom; j < n; ++j) {
                if (messages[j].tool_call_id == m.tool_call_id) {
                    // Pair straddles boundary: keep both by moving keepFrom
                    // past the earlier of the two messages is WRONG — we want
                    // both on the keep side, so move keepFrom to the smaller
                    // of {i+1 of the dropped counterpart}? Actually we must
                    // move keepFrom to <= min(i, j) so that BOTH survive.
                    // i < keepFrom <= j, so the dropped index is i. Move
                    // keepFrom back to i so the call is retained along with
                    // its result. But moving keepFrom backward may re-introduce
                    // a previously-dropped round; loop until stable.
                    std::size_t target = (i < j) ? i : j;
                    if (target < keepFrom) {
                        keepFrom = target;
                        advanced = true;
                    }
                    break;
                }
            }
        }
    }

    // If keepFrom fell at or below preamble, keep everything (safety).
    if (keepFrom <= preamble) {
        return messages;
    }

    // Build the kept vector: preamble [0..preamble) + [keepFrom..n).
    std::vector<Msg> kept;
    kept.reserve(preamble + (n - keepFrom));
    kept.insert(kept.end(), messages.begin(),
                messages.begin() + static_cast<std::ptrdiff_t>(preamble));
    kept.insert(kept.end(), messages.begin() + static_cast<std::ptrdiff_t>(keepFrom),
                messages.end());
    return kept;
}

}  // namespace

HistoryTrimNode::HistoryTrimNode(std::string name, graphflow::core::EventBus* bus,
                                 graphflow::core::Blackboard* blackboard,
                                 std::shared_ptr<AgentRuntimeContext> context,
                                 const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool HistoryTrimNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus wired by the pipeline
    // builder. Both the initial pass (from SkillDiscoveryNode) and the
    // loop-back (from the tool-handling path after a tool round or ask_user
    // answer) now arrive on the same "FlowToken" label, so a single
    // subscription suffices. The previous distinct handlers
    // (handleFlowToken / handleFlowToken) performed the same
    // transformation and re-emit, so they collapse into one handleFlow().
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

void HistoryTrimNode::handleFlow(FlowToken& token) {
    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        return;
    }

    // Apply the trim transformation to the conversation history. The pure
    // helper enforces the assistant-tool-call / tool-result grouping
    // invariant (both are retained or both dropped). On the loop-back path
    // (after a tool round or ask_user answer) new messages may have grown the
    // history past the round cap, so trimming is re-run idempotently.
    session().messages = trimHistory(std::move(session().messages),
                                     config().history.maxRounds);

    // Emit the unified main-flow advance edge. AutoCompactNode subscribes to
    // the "FlowToken" label and continues the maintenance chain.
    publishEdge<FlowToken>("FlowToken", FlowToken{token.generation});
}

}  // namespace agent_engine
