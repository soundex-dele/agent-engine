#ifndef AGENT_ENGINE_SKILLS_SKILL_LOADER_H
#define AGENT_ENGINE_SKILLS_SKILL_LOADER_H

#include "skill_types.h"
#include <string>
#include <vector>
#include <optional>

namespace agent_engine {

/**
 * @brief Loads skills from filesystem directories
 *
 * Directory structure: skills/skill-name/SKILL.md
 *
 * Each skill is a directory containing a SKILL.md file with YAML frontmatter.
 */
class SkillLoader {
public:
    /**
     * @brief Load all skills from a directory
     * @param base_path Path to skills/ directory
     * @return Vector of loaded skills
     */
    static std::vector<SkillInfo> loadFromDirectory(const std::string& basePath);

    /**
     * @brief Load a single skill from its directory
     * @param skill_dir Path to skill-name/ directory (contains SKILL.md)
     * @return Loaded skill, or nullopt if invalid
     */
    static std::optional<SkillInfo> loadSkill(const std::string& skillDir);

    /**
     * @brief Check if a path is a valid skill directory
     * @param path Path to check
     * @return True if path contains SKILL.md
     */
    static bool isSkillDirectory(const std::string& path);

    /**
     * @brief Read file contents
     * @param file_path Path to file
     * @return File contents, or nullopt on error
     */
    static std::optional<std::string> readFile(const std::string& file_path);

private:
    static constexpr std::string_view SKILL_FILENAME = "SKILL.md";
};

} // namespace agent_engine

#endif // AGENT_ENGINE_SKILLS_SKILL_LOADER_H
