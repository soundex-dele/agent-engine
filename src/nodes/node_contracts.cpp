#include "agent_engine/nodes/node_contracts.h"

#include <algorithm>
#include <string_view>

namespace agent_engine {

using namespace std::literals::string_view_literals;

namespace {

// ============================================================================
// The agent-workflow node contracts.
// ============================================================================
//
// This static table is the single source of truth for which event labels each
// node class may consume (inputs) and emit (outputs), and whether the node is
// fallible. After the FlowToken+condition unification, EVERY routed edge is a
// FlowToken — branch intent (final/error/snapshot/progress) is expressed by the
// edge `condition` label, not by a separate edge data type. The validator
// checks local source/target data-type compatibility only (label == "FlowToken"
// on both sides); it does NOT check condition, so condition routing is a
// runtime concern enforced by GraphNode::publish(event, condition) filtering.
//
// `fallible` is DESCRIPTIVE local metadata: it signals that the node MAY route
// condition=error. It is a hint, not an enforced invariant — the graph
// validator does NOT require every fallible class to reach AgentErrorNode
// (there is no class-based reachability check). The validator only verifies
// local source/target FlowToken compatibility per path pair.
//
// Input/output labels: routed edges are "FlowToken" (the condition label
// expresses the branch); ingress edges use the control-payload names
// ("ResumeRequested", "CancelRequested", "SubmitRequested"); the public
// AgentEvent emissions use the human-readable labels "public question",
// "public completion", "public failure", "public progress".

// clang-format off
const AgentNodeContract kAgentNodeContracts[] = {
    {
        "AgentUserInputNode"sv,
        { "SubmitRequested"sv },  // ingress
        { "FlowToken"sv },  // main (condition empty) + snapshot (condition=snapshot) + error (condition=error), all FlowToken
        true
    },
    {
        "AgentQueryInitializationNode"sv,
        { "FlowToken"sv },
        { "FlowToken"sv },  // main + error
        true
    },
    {
        "AgentSkillDiscoveryNode"sv,
        { "FlowToken"sv },
        { "FlowToken"sv },  // main + progress + error
        true
    },
    {
        "AgentHistoryTrimNode"sv,
        { "FlowToken"sv },
        { "FlowToken"sv },  // main + error
        true
    },
    {
        "AgentAutoCompactNode"sv,
        { "FlowToken"sv },
        { "FlowToken"sv },  // main + snapshot + error
        true
    },
    {
        "AgentFunctionResultClearingNode"sv,
        { "FlowToken"sv },
        { "FlowToken"sv },  // main + error
        true
    },
    {
        "AgentSystemPromptAssemblyNode"sv,
        { "FlowToken"sv },
        { "FlowToken"sv },  // main + error
        true
    },
    {
        "AgentClawLLMNode"sv,
        { "FlowToken"sv },
        { "FlowToken"sv, "public progress"sv },  // main + error
        true
    },
    {
        // AssistantDispatchNode: routes a completion to condition=final (no
        // tool calls, content packed into the FlowToken's payload->finalContent)
        // or the main FlowToken (the complete ordered tool-call list packed into
        // the FlowToken's payload->toolCalls), or condition=error. Consumes a
        // FlowToken carrying the completion in payload->completion.
        "AgentAssistantDispatchNode"sv,
        { "FlowToken"sv },
        { "FlowToken"sv },  // final + main + error
        true
    },
    {
        // ToolHandlingNode: the unified tool-handling node. Consumes FlowToken
        // (pulling the tool calls from payload->toolCalls) plus
        // ResumeRequested/CancelRequested ingress. Emits FlowToken (history
        // loop-back), a public question when a call needs user approval, and
        // condition=error on internal failure (via publishFailure).
        "AgentToolHandlingNode"sv,
        { "FlowToken"sv, "ResumeRequested"sv, "CancelRequested"sv },
        { "FlowToken"sv, "public question"sv },  // main + error
        true
    },
    {
        // FinalResponseNode: terminal success. Consumes condition=final
        // FlowToken; publishes the public completion event and a
        // condition=snapshot FlowToken side edge to TranscriptPersistence.
        "AgentFinalResponseNode"sv,
        { "FlowToken"sv },  // final
        { "public completion"sv, "FlowToken"sv },  // snapshot + error
        true
    },
    {
        // ErrorNode: terminal failure. Consumes condition=error FlowToken;
        // publishes the public failure event and a condition=snapshot FlowToken
        // side edge. Non-fallible: it never routes condition=error for its own
        // routing (it IS the terminal failure handler).
        "AgentErrorNode"sv,
        { "FlowToken"sv },  // error
        { "public failure"sv, "FlowToken"sv },  // snapshot
        false
    },
    {
        // TranscriptPersistenceNode: side-effect node. Consumes condition=
        // snapshot FlowToken. Emits only a nonfatal condition=progress
        // FlowToken edge. Non-fallible.
        "AgentTranscriptPersistenceNode"sv,
        { "FlowToken"sv },  // snapshot
        { "FlowToken"sv },  // progress
        false
    }
};
// clang-format on

}  // namespace

const AgentNodeContract* findAgentNodeContract(
    std::string_view nodeClass) noexcept {
    auto it = std::find_if(
        std::begin(kAgentNodeContracts), std::end(kAgentNodeContracts),
        [&](const AgentNodeContract& c) { return c.nodeClass == nodeClass; });
    return it != std::end(kAgentNodeContracts) ? &*it : nullptr;
}

}  // namespace agent_engine
