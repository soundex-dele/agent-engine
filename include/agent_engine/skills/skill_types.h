#ifndef AGENT_ENGINE_SKILLS_SKILL_TYPES_H
#define AGENT_ENGINE_SKILLS_SKILL_TYPES_H

#include <string>
#include <vector>
#include <optional>
#include <unordered_map>
#include <nlohmann/json.hpp>

namespace agent_engine {

/**
 * @brief Skill metadata and content
 *
 * Follows Claude-Code SKILL.md format with YAML frontmatter.
 * Skills provide instruction content injected into agent's system prompt.
 */
struct SkillInfo {
    // === Metadata from frontmatter ===

    /// Skill name (directory name or registered name)
    std::string name;

    /// Brief description of what the skill does
    std::string description;

    /// Usage guidance for when to invoke this skill
    std::optional<std::string> when_to_use;

    /// Model override (e.g., "haiku", "sonnet", "opus")
    std::optional<std::string> model;

    /// Skill version
    std::optional<std::string> version;

    /// Whether users can invoke via /skill-name
    bool user_invocable = true;

    // === Path patterns for conditional activation ===

    /// Glob patterns for file paths this skill applies to
    /// When set, skill is only activated when model touches matching files
    std::vector<std::string> paths;

    // === Content ===

    /// Markdown content (after frontmatter)
    std::string content;

    /// Base directory for skill resources
    std::string base_directory;

    // === Source tracking ===

    /// Where the skill was loaded from
    enum class Source {
        FILESYSTEM,   ///< Loaded from skills/ directory
        BUNDLED,      ///< Compiled into binary
        PLUGIN        ///< From external plugin
    };

    Source source = Source::FILESYSTEM;

    // === Serialization ===

    nlohmann::json toJson() const {
        nlohmann::json j = {
            {"name", name},
            {"description", description},
            {"user_invocable", user_invocable},
            {"content", content},
            {"source", source == Source::BUNDLED ? "bundled" :
                      source == Source::PLUGIN ? "plugin" : "filesystem"}
        };

        if (when_to_use) j["when_to_use"] = *when_to_use;
        if (model) j["model"] = *model;
        if (version) j["version"] = *version;
        if (!paths.empty()) j["paths"] = paths;
        if (!base_directory.empty()) j["base_directory"] = base_directory;

        return j;
    }

    static SkillInfo fromJson(const nlohmann::json& j) {
        SkillInfo info;
        if (j.contains("name")) j["name"].get_to(info.name);
        if (j.contains("description")) j["description"].get_to(info.description);
        if (j.contains("when_to_use") && !j["when_to_use"].is_null()) {
            info.when_to_use = j["when_to_use"].get<std::string>();
        }
        if (j.contains("model") && !j["model"].is_null()) {
            info.model = j["model"].get<std::string>();
        }
        if (j.contains("version") && !j["version"].is_null()) {
            info.version = j["version"].get<std::string>();
        }
        if (j.contains("user_invocable")) {
            j["user_invocable"].get_to(info.user_invocable);
        }
        if (j.contains("paths")) {
            j["paths"].get_to(info.paths);
        }
        if (j.contains("content")) j["content"].get_to(info.content);
        if (j.contains("base_directory")) {
            j["base_directory"].get_to(info.base_directory);
        }
        if (j.contains("source")) {
            std::string src = j["source"].get<std::string>();
            if (src == "bundled") info.source = Source::BUNDLED;
            else if (src == "plugin") info.source = Source::PLUGIN;
            else info.source = Source::FILESYSTEM;
        }
        return info;
    }
};

/**
 * @brief Parsed YAML frontmatter from SKILL.md
 */
struct SkillFrontmatter {
    std::optional<std::string> name;
    std::optional<std::string> description;
    std::optional<std::string> when_to_use;
    std::optional<std::string> model;
    std::optional<std::string> version;
    std::optional<bool> user_invocable;
    std::optional<std::string> paths;  // Comma-separated or YAML list
};

/**
 * @brief Bundled skill definition for compile-time registration
 */
struct BundledSkillDefinition {
    std::string name;
    std::string description;
    std::string content;                    // Markdown content
    std::optional<std::string> when_to_use;
    std::optional<std::string> model;
    bool user_invocable = true;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_SKILLS_SKILL_TYPES_H
