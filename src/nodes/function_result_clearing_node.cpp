#include "agent_engine/nodes/function_result_clearing_node.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "agent_engine/core/types.h"

namespace agent_engine {

namespace {

// The marker that replaces the content of older (non-recent) tool results.
// The exact string is load-bearing: tests assert on this marker text.
constexpr const char* kClearedToolResultMarker =
    "[Old tool result content cleared]";

// ----------------------------------------------------------------------------
// clearOldFunctionResults
// ----------------------------------------------------------------------------
//
// Walks `messages` and, for tool-RESULT messages (role==TOOL with a non-empty
// tool_call_id), replaces the `content` of all but the most recent
// `keepRecent` tool results with kClearedToolResultMarker. The tool_call_id,
// role, and all other fields are preserved so call/result structural links by
// id remain intact. Assistant tool-call messages are never modified.
//
// keepRecent <= 0 clears every tool result's content.
std::vector<agent_engine::Message> clearOldFunctionResults(
    std::vector<agent_engine::Message> messages, int keepRecent) {
    if (messages.empty()) {
        return messages;
    }

    using Msg = agent_engine::Message;

    // Identify the indices of all tool-result messages, preserving order.
    std::vector<std::size_t> resultIndices;
    for (std::size_t i = 0; i < messages.size(); ++i) {
        const auto& m = messages[i];
        if (m.role == agent_engine::MessageRole::TOOL &&
            !m.tool_call_id.empty()) {
            resultIndices.push_back(i);
        }
    }

    if (resultIndices.empty()) {
        return messages;
    }

    // Keep the content of the last `keepRecent` results; clear the rest.
    // If keepRecent <= 0, clear all; if keepRecent >= count, clear none.
    std::size_t keepCount = (keepRecent > 0)
        ? static_cast<std::size_t>(keepRecent)
        : 0;
    if (keepCount > resultIndices.size()) {
        keepCount = resultIndices.size();
    }
    const std::size_t clearCount = resultIndices.size() - keepCount;

    for (std::size_t k = 0; k < clearCount; ++k) {
        std::size_t idx = resultIndices[k];
        // Only overwrite content; leave role, tool_call_id, etc. untouched so
        // the structural link to the assistant tool call is preserved. The
        // operation is idempotent: re-clearing an already-cleared result
        // just writes the same marker again.
        messages[idx].content = kClearedToolResultMarker;
    }
    return messages;
}

}  // namespace

FunctionResultClearingNode::FunctionResultClearingNode(
    std::string name, graphflow::core::EventBus* bus,
    graphflow::core::Blackboard* blackboard,
    std::shared_ptr<AgentRuntimeContext> context,
    const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool FunctionResultClearingNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus wired by the pipeline
    // builder. Find the matching subInfo by dataType label. Per the adopted
    // linear topology (History -> Compact -> FRC), this node has a single
    // input edge from AutoCompactNode; it does NOT also subscribe to its own
    // output (that would loop, since this node emits FlowToken itself).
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

void FunctionResultClearingNode::handleFlow(FlowToken& token) {
    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        return;
    }

    // Clear old tool-result content while preserving the most recent
    // config().history.frcKeepRecent results and all structural ids.
    session().messages = clearOldFunctionResults(
        std::move(session().messages), config().history.frcKeepRecent);

    // Context is fully prepared: signal prompt assembly to continue via the
    // unified main-flow advance edge. The FlowToken carries the originating
    // generation.
    publishEdge<FlowToken>("FlowToken", FlowToken{token.generation});
}

}  // namespace agent_engine
