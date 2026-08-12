#ifndef AGENT_ENGINE_COMPOSITION_DEFAULT_TOOL_WIRING_H
#define AGENT_ENGINE_COMPOSITION_DEFAULT_TOOL_WIRING_H

#include <memory>

#include "agent_engine/skills/skills_manager.h"
#include "agent_engine/tools/subagent_executor.h"
#include "agent_engine/tools/tool_manager.h"

namespace agent_engine {

// ============================================================================
// registerDefaultTools
// ============================================================================
//
// Registers the canonical built-in tool set onto a ToolManager. This is the
// single source of truth for which built-in tools an agent runtime advertises
// by default; it is shared by both the standalone ClawAgentEngine and the
// media_engine::agent_workflow runtime (which will wire a workflow-backed
// ISubagentExecutor).
//
// Registered tools (active):
//   Read, Write, TodoWrite, AskUserQuestion, Bash, Edit, Glob, Grep, Skill
//   (SkillTool takes the skills_manager), and Agent (AgentTool wired to the
//   provided subagent_executor; when `subagent_executor` is null, AgentTool is
//   still registered and will surface its "no subagent executor bound" error
//   if invoked — this is the standalone-Claw behavior).
//
// Commented-out registrations (ListDirectory, WebSearch, WebFetch,
// EnterPlanMode, ExitPlanMode) are intentionally NOT registered here, matching
// the prior ClawAgentEngine::initializeDefaultTools behavior.
void registerDefaultTools(ToolManager& tool_manager,
                          std::shared_ptr<SkillsManager> skills_manager,
                          std::shared_ptr<ISubagentExecutor> subagent_executor);

}  // namespace agent_engine

#endif  // AGENT_ENGINE_COMPOSITION_DEFAULT_TOOL_WIRING_H
