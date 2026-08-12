#include "agent_engine/composition/default_tool_wiring.h"

#include <memory>
#include <utility>

#include "agent_engine/tools/agent_tool.h"
#include "agent_engine/tools/ask_user_question_tool.h"
#include "agent_engine/tools/bash_tool.h"
#include "agent_engine/tools/edit_tool.h"
#include "agent_engine/tools/glob_tool.h"
#include "agent_engine/tools/grep_tool.h"
#include "agent_engine/tools/skill_tool.h"
#include "agent_engine/tools/todo_write_tool.h"
#include "agent_engine/tools/file_tools.h"
#include "utils/logger.h"

namespace agent_engine {

void registerDefaultTools(ToolManager& tool_manager,
                          std::shared_ptr<SkillsManager> skills_manager,
                          std::shared_ptr<ISubagentExecutor> subagent_executor) {
    // Register ReadTool
    tool_manager.registerTool(ReadTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
        return std::make_unique<ReadTool>();
    });

    // Register WriteTool
    tool_manager.registerTool(WriteTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
        return std::make_unique<WriteTool>();
    });

    // Register ListDirectoryTool
    // tool_manager.registerTool(ListDirectoryTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
    //     return std::make_unique<ListDirectoryTool>();
    // });

    // Register AgentTool, wired to the provided subagent executor. When the
    // executor is null (standalone ClawAgentEngine), the tool is still
    // registered and surfaces its "no subagent executor bound" error if
    // invoked.
    auto agent_tool = std::make_unique<AgentTool>();
    agent_tool->setSubagentExecutor(subagent_executor);
    tool_manager.registerTool("Agent", std::move(agent_tool));
    LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: Agent");

    // Register TodoWriteTool
    tool_manager.registerTool(TodoWriteTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
        return std::make_unique<TodoWriteTool>();
    });
    LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << TodoWriteTool::TOOL_NAME);

    // Register WebSearchTool
    // tool_manager.registerTool(WebSearchTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
    //     return std::make_unique<WebSearchTool>();
    // });
    // LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << WebSearchTool::TOOL_NAME);

    // // Register WebFetchTool
    // tool_manager.registerTool(WebFetchTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
    //     return std::make_unique<WebFetchTool>();
    // });
    // LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << WebFetchTool::TOOL_NAME);

    // // Register EnterPlanModeTool
    // tool_manager.registerTool(EnterPlanModeTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
    //     return std::make_unique<EnterPlanModeTool>();
    // });
    // LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << EnterPlanModeTool::TOOL_NAME);

    // // Register ExitPlanModeTool
    // tool_manager.registerTool(ExitPlanModeTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
    //     return std::make_unique<ExitPlanModeTool>();
    // });
    // LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << ExitPlanModeTool::TOOL_NAME);

    // Register AskUserQuestionTool
    tool_manager.registerTool(AskUserQuestionTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
        return std::make_unique<AskUserQuestionTool>();
    });
    LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << AskUserQuestionTool::TOOL_NAME);

    // Register BashTool
    tool_manager.registerTool(BashTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
        return std::make_unique<BashTool>();
    });
    LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << BashTool::TOOL_NAME);

    // Register EditTool
    tool_manager.registerTool(EditTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
        return std::make_unique<EditTool>();
    });
    LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << EditTool::TOOL_NAME);

    // Register GlobTool
    tool_manager.registerTool(GlobTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
        return std::make_unique<GlobTool>();
    });
    LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << GlobTool::TOOL_NAME);

    // Register GrepTool
    tool_manager.registerTool(GrepTool::TOOL_NAME, []() -> std::unique_ptr<Tool> {
        return std::make_unique<GrepTool>();
    });
    LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << GrepTool::TOOL_NAME);

    // Register SkillTool (requires SkillsManager)
    tool_manager.registerTool(SkillTool::TOOL_NAME, [skills_manager]() -> std::unique_ptr<Tool> {
        return std::make_unique<SkillTool>(skills_manager);
    });
    LOG_INFO("AgentEngine", "registerDefaultTools: Registered tool: " << SkillTool::TOOL_NAME);

    LOG_INFO("AgentEngine", "registerDefaultTools: default tools initialized");
}

}  // namespace agent_engine
