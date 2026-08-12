#ifndef AGENT_ENGINE_TOOLS_PLAN_MODE_TOOL_H
#define AGENT_ENGINE_TOOLS_PLAN_MODE_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <memory>

namespace agent_engine {

/**
 * @brief Tool for entering plan mode
 *
 * Following TypeScript EnterPlanModeTool pattern from Claude Code.
 * Used to request permission to enter plan mode for complex tasks.
 *
 * Features:
 * - Switch to read-only planning mode
 * - Prevent code edits during planning
 * - Enable exploration and design phase
 */
class EnterPlanModeTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "EnterPlanMode";
    static constexpr const char* TOOL_DESCRIPTION = "Request permission to enter plan mode for complex tasks requiring exploration and design before implementation.";

    EnterPlanModeTool();
    ~EnterPlanModeTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input (empty for this tool)
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

    /**
     * @brief Set callback for plan mode state changes
     * @param callback Function to call when plan mode changes
     */
    void setPlanModeCallback(std::function<void(bool)> callback);

private:
    std::function<void(bool)> m_planModeCallback;
};

/**
 * @brief Tool for exiting plan mode
 *
 * Following TypeScript ExitPlanModeTool pattern from Claude Code.
 * Used to present a plan for user approval and exit planning phase.
 *
 * Features:
 * - Present implementation plan for approval
 * - Request permission to proceed with implementation
 * - Configure allowed prompts for implementation
 */
class ExitPlanModeTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "ExitPlanMode";
    static constexpr const char* TOOL_DESCRIPTION = "Present your implementation plan for user approval and exit plan mode to begin implementation.";

    ExitPlanModeTool();
    ~ExitPlanModeTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing plan details
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

    /**
     * @brief Set callback for plan mode state changes
     * @param callback Function to call when plan mode changes
     */
    void setPlanModeCallback(std::function<void(bool)> callback);

    /**
     * @brief Set callback for plan approval
     * @param callback Function to call when plan is approved
     */
    void setPlanApprovalCallback(std::function<void()> callback);

private:
    std::function<void(bool)> m_planModeCallback;
    std::function<void()> m_planApprovalCallback;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_PLAN_MODE_TOOL_H
