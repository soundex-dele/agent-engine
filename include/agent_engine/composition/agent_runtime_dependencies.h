#ifndef AGENT_ENGINE_COMPOSITION_AGENT_RUNTIME_DEPENDENCIES_H
#define AGENT_ENGINE_COMPOSITION_AGENT_RUNTIME_DEPENDENCIES_H

#include <memory>
#include <string>

#include "agent_engine/core/types.h"  // brings in the claw type enums/structs
#include "agent_engine/llm/llm_manager.h"  // agent_engine::LLMManager
#include "agent_engine/skills/skills_manager.h"  // agent_engine::SkillsManager
#include "agent_engine/tools/permission_manager.h"  // agent_engine::PermissionManager
#include "agent_engine/tools/subagent_executor.h"  // agent_engine::ISubagentExecutor
#include "agent_engine/tools/tool_manager.h"  // agent_engine::ToolManager
#include "agent_engine/tools/tool_orchestrator.h"  // agent_engine::ToolOrchestrator
#include "agent_engine/runtime/transcript_store.h"  // TranscriptStore

namespace agent_engine {

// ============================================================================
// AgentRuntimeDependencies
// ============================================================================
//
// The shared Claw runtime handles an agent workflow run depends on. This is
// the migration target for the per-agent runtime: the shared LLM/skills
// handles are process-wide, while the per-agent permission/tools/orchestrator
// handles are agent-scoped.
//
// All members are shared_ptr so the struct is default-constructible (all null)
// and trivially copyable/movable. A null `tools`/`orchestrator`/`subagents`
// indicates the dependency has not been wired yet (later task). The struct is
// intentionally minimal — factory wiring that populates it belongs in a later
// task; do NOT break the existing AgentRuntimeContext constructor.
struct AgentRuntimeDependencies {
    std::shared_ptr<agent_engine::LLMManager> llm;
    std::shared_ptr<agent_engine::SkillsManager> skills;
    std::shared_ptr<agent_engine::PermissionManager> permissions;
    std::shared_ptr<agent_engine::ToolManager> tools;
    std::shared_ptr<agent_engine::ToolOrchestrator> orchestrator;
    std::shared_ptr<agent_engine::ISubagentExecutor> subagents;
    // Transcript persistence store (Task 9). Null until wired (Task 12);
    // TranscriptPersistenceNode treats a null store as a no-op so persistence
    // is optional and never blocks the main workflow.
    std::shared_ptr<TranscriptStore> transcripts;

    // This agent's own authoritative recursion depth (0 = top-level agent).
    // Stamped by the manager at agent creation (child = parent depth + 1) and
    // copied onto the turn context by QueryInitializationNode. The
    // EngineSubagentExecutor reads the parent agent's depth (via the manager)
    // to enforce the maxAgentDepth bound — model-supplied depth is never
    // trusted. Default 0 so top-level agents are unaffected.
    int depth = 0;

    // ---- Parent runtime metadata (Task 10, additive) ----------------------
    // Authoritative parent depth/chain/session carried into a child agent so
    // the EngineSubagentExecutor can enforce depth bounds and correlate
    // children without trusting model-supplied JSON. Filled by the executor
    // from the parent runtime's turn state when launching a child; left
    // default (0 / empty) for top-level agents. Optional — only read by the
    // executor; default-constructs to 0 / empty so existing call sites are
    // unaffected.
    int parentDepth = 0;
    std::string parentChainId;
    std::string parentSessionId;

    AgentRuntimeDependencies() = default;
};

}  // namespace agent_engine
#endif  // AGENT_ENGINE_COMPOSITION_AGENT_RUNTIME_DEPENDENCIES_H
