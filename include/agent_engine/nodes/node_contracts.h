#ifndef AGENT_WORKFLOW_NODES_NODE_CONTRACTS_H
#define AGENT_WORKFLOW_NODES_NODE_CONTRACTS_H

#include <string_view>
#include <vector>

namespace agent_engine {

// ============================================================================
// AgentNodeContract
// ============================================================================
//
// A declarative contract describing one workflow node class's input/output
// event labels and whether it is fallible. After the FlowToken+condition
// unification, the graph carries EVERY routed edge as a FlowToken; branch
// intent (final/error/snapshot/progress) is expressed by the edge `condition`
// label, not by a separate edge data type.
//
// `nodeClass` is the canonical class name used in agent_workflow.json
// (e.g. "AgentUserInputNode"). `inputs`/`outputs` are the data-type labels
// the validator matches against path entry `edge` fields: routed edges are
// "FlowToken" (condition distinguishes the branch); ingress edges use the
// control-payload names ("SubmitRequested", "ResumeRequested",
// "CancelRequested"); public AgentEvent emissions use the human-readable
// labels "public question", "public completion", "public failure",
// "public progress".
//
// `fallible` is DESCRIPTIVE metadata: a hint that the node MAY route
// condition=error. It does NOT imply the validator enforces error-path
// reachability — the validator only checks local source/target FlowToken
// compatibility per path pair (no class-based path checks, no requirement
// that a fallible class reach AgentErrorNode, and no requirement that every
// declared output appear in a path). Condition routing is a runtime concern
// enforced by GraphNode::publish(event, condition) filtering.
//
// `findAgentNodeContract(nodeClass)` returns a pointer into a static table of
// the agent-workflow node contracts, or nullptr when `nodeClass` is not a
// known agent-workflow node class. The pointer remains valid for program
// lifetime (points into static storage).
struct AgentNodeContract {
    std::string_view nodeClass;
    std::vector<std::string_view> inputs;
    std::vector<std::string_view> outputs;
    bool fallible;
};

// Returns a pointer to the contract for `nodeClass`, or nullptr if unknown.
// The pointer points into static storage and is safe to retain.
const AgentNodeContract* findAgentNodeContract(std::string_view nodeClass) noexcept;

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_NODE_CONTRACTS_H
