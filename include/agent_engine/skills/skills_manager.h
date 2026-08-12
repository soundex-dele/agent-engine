#ifndef AGENT_ENGINE_SKILLS_SKILLS_MANAGER_H
#define AGENT_ENGINE_SKILLS_SKILLS_MANAGER_H

#include "skill_types.h"
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <functional>

namespace agent_engine {

/**
 * @brief Main interface for skill management
 *
 * Combines filesystem skills and bundled skills into a unified registry.
 * Thread-safe for concurrent access.
 *
 * Usage:
 *   auto manager = std::make_shared<SkillsManager>();
 *   manager->loadFromDirectory("/path/to/skills");
 *   manager->registerBundledSkill("my-skill", {...});
 *
 *   // Get skill content for system prompt
 *   std::string prompt = manager->buildSystemPrompt();
 */
class SkillsManager {
public:
    SkillsManager();
    ~SkillsManager() = default;

    // === Loading Skills ===

    /**
     * @brief Load all skills from a filesystem directory
     * @param path Path to skills/ directory
     * @return Number of skills loaded
     */
    size_t loadFromDirectory(const std::string& path);

    /**
     * @brief Register a bundled (compiled-in) skill
     * @param skill Skill info to register
     */
    void registerBundledSkill(const SkillInfo& skill);

    /**
     * @brief Register a bundled skill from definition
     * @param name Skill name
     * @param def Bundled skill definition
     */
    void registerBundledSkill(const std::string& name, const BundledSkillDefinition& def);

    /**
     * @brief Register a bundled skill from raw content
     * @param name Skill name
     * @param content Markdown content (may include frontmatter)
     */
    void registerBundledSkill(const std::string& name, const std::string& content);

    /**
     * @brief Load all bundled skills from BundledSkillRegistry
     */
    void loadBundledSkills();

    /**
     * @brief Clear all loaded skills
     */
    void clear();

    // === Accessing Skills ===

    /**
     * @brief Get a skill by name
     * @param name Skill name
     * @return Skill info, or nullptr if not found
     */
    std::shared_ptr<SkillInfo> getSkill(const std::string& name) const;

    /**
     * @brief Check if a skill exists
     * @param name Skill name
     */
    bool hasSkill(const std::string& name) const;

    /**
     * @brief List all loaded skills
     * @return Vector of skill pointers
     */
    std::vector<std::shared_ptr<SkillInfo>> listSkills() const;

    /**
     * @brief Get skill names only (lightweight)
     * @return Vector of skill names
     */
    std::vector<std::string> listSkillNames() const;

    /**
     * @brief Get number of loaded skills
     */
    size_t size() const;

    // === Conditional Skills (path-based activation) ===

    /**
     * @brief Get skills that match a given file path
     * Used for conditional skill activation
     * @param file_path File path to match against skill paths patterns
     * @return Vector of matching skills
     */
    std::vector<std::shared_ptr<SkillInfo>> getSkillsForPath(const std::string& file_path) const;

    // === System Prompt Integration ===

    /**
     * @brief Build skill content for system prompt
     * Combines multiple skills into a single prompt string
     * @param skill_names Skills to include (empty = all user-invocable)
     * @return Combined markdown content
     */
    std::string buildSystemPrompt(const std::vector<std::string>& skill_names = {}) const;

    /**
     * @brief Build skill content with a filter predicate
     * @param filter Predicate to filter skills
     * @return Combined markdown content
     */
    std::string buildSystemPrompt(
        std::function<bool(const SkillInfo&)> filter
    ) const;

private:
    mutable std::mutex m_mutex;
    std::unordered_map<std::string, std::shared_ptr<SkillInfo>> m_skills;

    /**
     * @brief Check if a path matches a glob pattern
     * @param pattern Glob pattern (*, **, {a,b})
     * @param path File path to match
     * @return True if path matches pattern
     */
    bool matchesPath(const std::string& pattern, const std::string& path) const;

    /**
     * @brief Convert glob pattern to regex
     * @param pattern Glob pattern
     * @return Regex string
     */
    std::string globToRegex(const std::string& pattern) const;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_SKILLS_SKILLS_MANAGER_H
