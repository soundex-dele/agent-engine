#include "agent_engine/tools/skill_tool.h"
#include "agent_engine/skills/skills_manager.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <sstream>

namespace agent_engine {

// ============================================================================
// Constructor/Destructor
// ============================================================================

SkillTool::SkillTool(std::shared_ptr<SkillsManager> skills_manager)
    : m_skillsManager(skills_manager)
{
    LOG_INFO("AgentEngine", "SkillTool: Initialized");
}

// ============================================================================
// Tool Interface
// ============================================================================

Tool::Info SkillTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "skill": {
                "type": "string",
                "description": "The name of the skill to execute"
            }
        },
        "required": ["skill"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

Future<ToolResult> SkillTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    ToolResult result;
    result.success = false;
    result.tool_name = TOOL_NAME;

    try {
        // Parse input JSON
        nlohmann::json input = nlohmann::json::parse(input_json);

        std::string skillName = input.value("skill", "");

        // Skill name is required
        if (skillName.empty()) {
            result.success = false;
            result.error_message = "Missing required parameter: 'skill'";
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        result = executeSkill(skillName);

    } catch (const nlohmann::json::parse_error& e) {
        result.success = false;
        result.error_message = "JSON parse error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "SkillTool: " << result.error_message);
    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = "Error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "SkillTool: " << result.error_message);
    }

    future.set(result);
    return future;
}

// ============================================================================
// Public Methods
// ============================================================================

void SkillTool::setSkillsManager(std::shared_ptr<SkillsManager> manager) {
    m_skillsManager = manager;
    LOG_INFO("AgentEngine", "SkillTool: Skills manager updated");
}

// ============================================================================
// Private Methods
// ============================================================================

ToolResult SkillTool::executeSkill(const std::string& skillName) {
    ToolResult result;
    result.success = false;
    result.tool_name = TOOL_NAME;

    if (!m_skillsManager) {
        result.error_message = "Skills manager not set";
        result.result = result.error_message;
        return result;
    }

    // Get skill info
    auto skillInfo = m_skillsManager->getSkill(skillName);
    if (!skillInfo) {
        result.error_message = "Skill '" + skillName + "' not found";
        result.result = result.error_message;
        LOG_WARN("AgentEngine", "SkillTool: " << result.error_message);
        return result;
    }

    LOG_INFO("AgentEngine", "SkillTool: Executing skill '" << skillName << "'");

    // Return the skill content for the LLM to use
    std::ostringstream message;
    message << "# Skill: " << skillInfo->name << "\n\n";
    message << skillInfo->content;

    result.success = true;
    result.result = message.str();

    LOG_INFO("AgentEngine", "SkillTool: Skill '" << skillName << "' executed successfully");

    return result;
}

} // namespace agent_engine
