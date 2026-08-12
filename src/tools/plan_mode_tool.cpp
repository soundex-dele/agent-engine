#include "agent_engine/tools/plan_mode_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>

namespace agent_engine {

// ============================================================================
// EnterPlanModeTool Implementation
// ============================================================================

EnterPlanModeTool::EnterPlanModeTool()
    : m_planModeCallback(nullptr)
{
    LOG_INFO("AgentEngine", "EnterPlanModeTool: Initialized");
}

Tool::Info EnterPlanModeTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {},
        "additionalProperties": false
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = true;
    return info;
}

Future<ToolResult> EnterPlanModeTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    ToolResult result;
    result.success = false;
    result.tool_name = TOOL_NAME;

    try {
        // No input parameters needed
        LOG_INFO("AgentEngine", "EnterPlanModeTool: Entering plan mode");

        // Trigger callback if set
        if (m_planModeCallback) {
            m_planModeCallback(true);
        }

        std::ostringstream message;
        message << "Entered plan mode.\n\n";
        message << "In plan mode, you should:\n";
        message << "1. Thoroughly explore the codebase to understand existing patterns\n";
        message << "2. Identify similar features and architectural approaches\n";
        message << "3. Consider multiple approaches and their trade-offs\n";
        message << "4. Use AskUserQuestion if you need to clarify the approach\n";
        message << "5. Design a concrete implementation strategy\n";
        message << "6. When ready, use ExitPlanMode to present your plan for approval\n\n";
        message << "Remember: DO NOT write or edit any files yet. This is a read-only exploration and planning phase.";

        result.success = true;
        result.result = message.str();

        LOG_INFO("AgentEngine", "EnterPlanModeTool: Plan mode entered");

    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = "Error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "EnterPlanModeTool: " << result.error_message);
    }

    future.set(result);
    return future;
}

void EnterPlanModeTool::setPlanModeCallback(std::function<void(bool)> callback) {
    m_planModeCallback = callback;
}

// ============================================================================
// ExitPlanModeTool Implementation
// ============================================================================

ExitPlanModeTool::ExitPlanModeTool()
    : m_planModeCallback(nullptr)
    , m_planApprovalCallback(nullptr)
{
    LOG_INFO("AgentEngine", "ExitPlanModeTool: Initialized");
}

Tool::Info ExitPlanModeTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "plan": {
                "type": "string",
                "description": "The implementation plan to present for approval"
            },
            "allowedPrompts": {
                "type": "array",
                "items": {"type": "string"},
                "description": "Optional categories of allowed prompts during implementation"
            }
        },
        "required": ["plan"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = true;
    return info;
}

Future<ToolResult> ExitPlanModeTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    ToolResult result;
    result.success = false;
    result.tool_name = TOOL_NAME;

    try {
        // Parse input JSON
        nlohmann::json input = nlohmann::json::parse(input_json);

        if (!input.contains("plan")) {
            result.success = false;
            result.error_message = "Missing required parameter: 'plan'";
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        std::string plan = input["plan"].get<std::string>();

        LOG_INFO("AgentEngine", "ExitPlanModeTool: Presenting plan for approval");

        // In a real implementation, this would:
        // 1. Present the plan to the user
        // 2. Wait for approval/rejection
        // 3. Only proceed if approved

        // For now, auto-approve
        std::ostringstream message;
        message << "Plan approved. Exiting plan mode and beginning implementation.\n\n";
        message << "## Implementation Plan\n\n";
        message << plan << "\n\n";
        message << "You may now proceed with implementation following the approved plan.";

        result.success = true;
        result.result = message.str();

        // Trigger callbacks if set
        if (m_planApprovalCallback) {
            m_planApprovalCallback();
        }
        if (m_planModeCallback) {
            m_planModeCallback(false);
        }

        LOG_INFO("AgentEngine", "ExitPlanModeTool: Plan approved, exited plan mode");

    } catch (const nlohmann::json::parse_error& e) {
        result.success = false;
        result.error_message = "JSON parse error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "ExitPlanModeTool: " << result.error_message);
    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = "Error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "ExitPlanModeTool: " << result.error_message);
    }

    future.set(result);
    return future;
}

void ExitPlanModeTool::setPlanModeCallback(std::function<void(bool)> callback) {
    m_planModeCallback = callback;
}

void ExitPlanModeTool::setPlanApprovalCallback(std::function<void()> callback) {
    m_planApprovalCallback = callback;
}

} // namespace agent_engine
