#include "agent_engine/runtime/workflow_graph_validator.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "agent_engine/nodes/node_contracts.h"  // findAgentNodeContract

namespace agent_engine {

namespace {

using namespace std::literals::string_view_literals;

// ============================================================================
// Graph
// ============================================================================
//
// In-memory representation of the validated graph. `idToClass` maps each
// declared node id to its class name; it is used by Requirements 5/6 to
// resolve the source/target contract for each consecutive pipeline pair.
//
// The validator performs ONLY local-structure checks: it verifies arrays,
// IDs, classes, pipeline lengths, id references, and per-pair local event
// compatibility (the source's edge label must be in the source contract's
// outputs AND in the target contract's inputs). It does NOT build an
// adjacency list, does NOT compute reachability, does NOT require any
// particular class to be present, and does NOT require fallible classes to
// reach AgentErrorNode. Unconsumed declared outputs are legal.
struct Graph {
    // node id -> node class
    std::unordered_map<std::string, std::string> idToClass;
};

// Returns the `edge` string of a path entry, defaulting to "" when absent
// or non-string. The final entry in a path is a sink with an empty edge.
std::string entryType(const nlohmann::json& entry) {
    if (entry.is_object() && entry.contains("edge") &&
        entry["edge"].is_string()) {
        return entry["edge"].get<std::string>();
    }
    return "";
}

// Returns the `id` string of a path entry, or "" when absent/non-string.
std::string entryId(const nlohmann::json& entry) {
    if (entry.is_object() && entry.contains("id") && entry["id"].is_string()) {
        return entry["id"].get<std::string>();
    }
    return "";
}

}  // namespace

// ============================================================================
// WorkflowGraphValidator::validate
// ============================================================================
//
// Implements Requirements 1-6 (local-structure + exact-event-compatibility
// only). Returns on the FIRST failure with an InvalidConfiguration AgentError
// carrying a precise message. There are NO class-based reachability checks,
// NO requirement that any particular class be present, and NO requirement
// that fallible classes reach AgentErrorNode. A graph omitting Compact /
// ToolHandling / Final / Error validates as long as every present edge is
// locally compatible (source label in source outputs AND in target inputs).
// Unconsumed declared outputs are legal.
Result<bool> WorkflowGraphValidator::validate(
    const nlohmann::json& configs) const {
    // ---- Requirement 1: require JSON arrays `nodes` and `paths`. --------
    if (!configs.is_object() || !configs.contains("nodes") ||
        !configs["nodes"].is_array()) {
        return Result<bool>::failure(AgentError{
            ErrorCode::InvalidConfiguration,
            "workflow graph must contain a 'nodes' array", false});
    }
    if (!configs.contains("paths") || !configs["paths"].is_array()) {
        return Result<bool>::failure(AgentError{
            ErrorCode::InvalidConfiguration,
            "workflow graph must contain a 'paths' array", false});
    }

    Graph graph;

    // ---- Requirement 2: build id -> class, reject empty/duplicate IDs, ------
    // unknown classes, and the `*` wildcard (as an id OR a class).
    std::unordered_set<std::string> seenIds;
    for (const auto& node : configs["nodes"]) {
        if (!node.is_object() || !node.contains("id") ||
            !node["id"].is_string()) {
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "each node must have a string 'id'", false});
        }
        std::string id = node["id"].get<std::string>();
        if (id.empty()) {
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "node id must not be empty", false});
        }
        if (id == "*") {
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "wildcard '*' is not allowed as a node id", false});
        }
        if (!seenIds.insert(id).second) {
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "duplicate node id: " + id, false});
        }

        if (!node.contains("class") || !node["class"].is_string()) {
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "node '" + id + "' must have a string 'class'", false});
        }
        std::string cls = node["class"].get<std::string>();
        if (cls == "*") {
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "wildcard '*' is not allowed as a node class", false});
        }
        if (findAgentNodeContract(cls) == nullptr) {
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "unknown node class: " + cls, false});
        }
        graph.idToClass.emplace(std::move(id), std::move(cls));
    }

    // ---- Requirements 3-6: validate paths and check local event compat. --
    for (const auto& pipelineObj : configs["paths"]) {
        if (!pipelineObj.is_object() || !pipelineObj.contains("path") ||
            !pipelineObj["path"].is_array()) {
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "each path must contain a 'path' array", false});
        }
        const auto& entries = pipelineObj["path"];

        // ---- Requirement 3: reject paths with fewer than two entries. --
        if (entries.size() < 2) {
            std::string name =
                (pipelineObj.contains("name") &&
                 pipelineObj["name"].is_string())
                    ? pipelineObj["name"].get<std::string>()
                    : "<unnamed>";
            return Result<bool>::failure(AgentError{
                ErrorCode::InvalidConfiguration,
                "path '" + name +
                    "' must have at least two entries", false});
        }

        // ---- Requirement 4: reject references to unknown IDs. ----------------
        for (const auto& entry : entries) {
            std::string id = entryId(entry);
            if (id.empty()) {
                return Result<bool>::failure(AgentError{
                    ErrorCode::InvalidConfiguration,
                    "path entry must have a string 'id'", false});
            }
            if (graph.idToClass.find(id) == graph.idToClass.end()) {
                return Result<bool>::failure(AgentError{
                    ErrorCode::InvalidConfiguration,
                    "path references unknown node id: " + id, false});
            }
            if (id == "*") {
                return Result<bool>::failure(AgentError{
                    ErrorCode::InvalidConfiguration,
                    "wildcard '*' is not allowed in a path", false});
            }
        }

        // ---- Requirement 5: validate consecutive pairs' edge labels. -------
        // The final entry is a sink (empty edge); only validate pairs whose
        // source entry has a non-empty edge.
        for (std::size_t i = 0; i + 1 < entries.size(); ++i) {
            std::string srcId = entryId(entries[i]);
            std::string label = entryType(entries[i]);
            std::string dstId = entryId(entries[i + 1]);
            if (label.empty()) {
                // Source of this pair is a sink (no outgoing edge). Skip.
                continue;
            }
            const std::string& srcClass = graph.idToClass[srcId];
            const std::string& dstClass = graph.idToClass[dstId];
            const AgentNodeContract* srcContract = findAgentNodeContract(srcClass);
            const AgentNodeContract* dstContract = findAgentNodeContract(dstClass);
            // Classes were validated above, but be defensive.
            if (srcContract == nullptr) {
                return Result<bool>::failure(AgentError{
                    ErrorCode::InvalidConfiguration,
                    "unknown node class: " + srcClass, false});
            }
            if (dstContract == nullptr) {
                return Result<bool>::failure(AgentError{
                    ErrorCode::InvalidConfiguration,
                    "unknown node class: " + dstClass, false});
            }
            // The source's `edge` must be among the source contract's outputs.
            auto srcOutHas = std::find_if(
                srcContract->outputs.begin(), srcContract->outputs.end(),
                [&](std::string_view s) { return s == label; });
            if (srcOutHas == srcContract->outputs.end()) {
                return Result<bool>::failure(AgentError{
                    ErrorCode::InvalidConfiguration,
                    "node '" + srcId + "' (" + srcClass +
                        ") may not emit label '" + label + "'", false});
            }
            // The same label must be among the target contract's inputs.
            auto dstInHas = std::find_if(
                dstContract->inputs.begin(), dstContract->inputs.end(),
                [&](std::string_view s) { return s == label; });
            if (dstInHas == dstContract->inputs.end()) {
                return Result<bool>::failure(AgentError{
                    ErrorCode::InvalidConfiguration,
                    "node '" + dstId + "' (" + dstClass +
                        ") may not consume label '" + label + "'", false});
            }

            // ---- Requirement 6: local pair validated. ----------------------
            // The consecutive pair's edge label was found in BOTH the source
            // contract's outputs and the target contract's inputs above
            // (Requirement 5). No class-level adjacency is built and no
            // reachability is tracked: the validator enforces only this local
            // source/target event compatibility per pipeline pair.
        }
    }

    // ---- Requirement 8: first failure -> InvalidConfiguration. -------------
    // (Already handled inline above; reaching here means success.) No
    // class-based path or fallible-to-error reachability is enforced.
    return Result<bool>::success(true);
}

}  // namespace agent_engine
