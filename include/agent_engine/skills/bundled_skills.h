#ifndef AGENT_ENGINE_SKILLS_BUNDLED_SKILLS_H
#define AGENT_ENGINE_SKILLS_BUNDLED_SKILLS_H

#include "skill_types.h"
#include <unordered_map>
#include <string>

namespace agent_engine {

/**
 * @brief Registry for bundled (compiled-in) skills
 *
 * Bundled skills are compiled into the binary and available to all users.
 * They follow the same pattern as Claude-Code's bundled skills.
 *
 * Usage:
 *   // In a .cpp file:
 *   static BundledSkillRegistry::Registrar s_my_skill("my-skill", {
 *       .name = "my-skill",
 *       .description = "Does something useful",
 *       .content = R"(
 *   # My Skill
 *
 *   Instructions here...
 * )",
 *       .when_to_use = "When you need to do X",
 *       .user_invocable = true
 *   });
 */
class BundledSkillRegistry {
public:
    using SkillMap = std::unordered_map<std::string, BundledSkillDefinition>;

    /**
     * @brief Get singleton instance
     */
    static BundledSkillRegistry& instance() {
        static BundledSkillRegistry registry;
        return registry;
    }

    /**
     * @brief Register a bundled skill at static initialization
     * @param name Skill name (used as key)
     * @param def Skill definition
     */
    void registerSkill(const std::string& name, const BundledSkillDefinition& def) {
        m_skills[name] = def;
    }

    /**
     * @brief Get all registered bundled skills
     */
    const SkillMap& getSkills() const {
        return m_skills;
    }

    /**
     * @brief Check if a skill is registered
     */
    bool hasSkill(const std::string& name) const {
        return m_skills.find(name) != m_skills.end();
    }

    /**
     * @brief Get a specific bundled skill
     * @return Pointer to skill definition, or nullptr if not found
     */
    const BundledSkillDefinition* getSkill(const std::string& name) const {
        auto it = m_skills.find(name);
        return it != m_skills.end() ? &it->second : nullptr;
    }

    /**
     * @brief Clear all registered skills (for testing)
     */
    void clear() {
        m_skills.clear();
    }

    /**
     * @brief Helper class for static registration
     *
     * Usage:
     *   static BundledSkillRegistry::Registrar s_reg("skill-name", {...});
     */
    class Registrar {
    public:
        Registrar(const std::string& name, const BundledSkillDefinition& def) {
            BundledSkillRegistry::instance().registerSkill(name, def);
        }
    };

private:
    BundledSkillRegistry() = default;
    SkillMap m_skills;
};

/**
 * @brief Populate BundledSkillRegistry with all compiled-in skills.
 *
 * MUST be called before SkillsManager::loadBundledSkills(). This explicit
 * call is required — not optional — because agent_engine is a STATIC
 * library: the linker (/OPT:REF) drops any object file whose symbols are not
 * referenced elsewhere, which silently strips per-file static Registrar
 * objects. Because the agent factory calls this function, its defining
 * translation unit is always linked and the registration always runs.
 * Idempotent and thread-safe (guards on std::call_once).
 */
void initBundledSkills();

} // namespace agent_engine

#endif // AGENT_ENGINE_SKILLS_BUNDLED_SKILLS_H
