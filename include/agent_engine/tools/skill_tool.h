#ifndef AGENT_ENGINE_TOOLS_SKILL_TOOL_H
#define AGENT_ENGINE_TOOLS_SKILL_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <memory>

namespace agent_engine {

// Forward declaration
class SkillsManager;

/**
 * @brief Tool for skill activation
 *
 * Following TypeScript SkillTool pattern from Claude Code.
 * Enables dynamic skill loading and execution.
 */
class SkillTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "Skill";
    static constexpr const char* TOOL_DESCRIPTION = "Load and execute skills. Skills are predefined workflows that can be invoked for specific tasks.";

    explicit SkillTool(std::shared_ptr<SkillsManager> skills_manager);
    ~SkillTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing skill name
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

    /**
     * @brief Set the skills manager
     * @param manager Skills manager instance
     */
    void setSkillsManager(std::shared_ptr<SkillsManager> manager);

private:
    /**
     * @brief Load and execute a skill
     * @param skill_name Name of the skill to load
     * @return Skill execution result
     */
    ToolResult executeSkill(const std::string& skillName);

    std::shared_ptr<SkillsManager> m_skillsManager;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_SKILL_TOOL_H
