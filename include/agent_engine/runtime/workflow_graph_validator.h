#ifndef AGENT_WORKFLOW_RUNTIME_WORKFLOW_GRAPH_VALIDATOR_H
#define AGENT_WORKFLOW_RUNTIME_WORKFLOW_GRAPH_VALIDATOR_H

#include <nlohmann/json.hpp>

#include "agent_engine/protocol/result.h"  // Result, AgentError

namespace agent_engine {

// ============================================================================
// WorkflowGraphValidator
// ============================================================================
//
// Pre-build validator for an agent-workflow graph expressed in the JSON
// pipeline format (the structure documented by
// engine/agent_engine/examples/agent_workflow.json). The facade loads the
// graph, then calls validate() BEFORE constructing any nodes so a malformed
// graph fails fast with a precise InvalidConfiguration error instead of a
// confusing runtime crash.
//
// validate() implements the eight requirements from Task 2 Step 5 of the
// refactor plan:
//   1. require JSON arrays named `nodes` and `pipelines`;
//   2. build id -> class, reject empty/duplicate IDs, unknown classes, and
//      the `*` wildcard (as an id OR a class);
//   3. reject pipelines with fewer than two entries;
//   4. reject references to unknown node IDs in pipeline entries;
//   5. for every consecutive (src, dst) pair in a pipeline, validate the
//      source entry's `type` against the source node contract's outputs and
//      the same label against the target node contract's inputs;
//   6. build a labeled class-level adjacency list;
//   7. require class-based paths submit->final, dispatch->tool-loop,
//      dispatch->human, answer->completion, and every fallible class->error;
//   8. return Result<bool>::failure(AgentError{InvalidConfiguration, ...})
//      on the first failure, success(true) otherwise.
//
// The `type` field of the FINAL entry in a pipeline is empty (it is a sink),
// so consecutive-pair validation only runs when the source entry has a
// non-empty `type`.
class WorkflowGraphValidator {
public:
    // Validates the graph. On success returns Result<bool>::success(true).
    // On the first violation returns Result<bool>::failure with an
    // InvalidConfiguration AgentError carrying a precise message.
    Result<bool> validate(const nlohmann::json& configs) const;
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_RUNTIME_WORKFLOW_GRAPH_VALIDATOR_H
