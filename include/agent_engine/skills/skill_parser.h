#ifndef AGENT_ENGINE_SKILLS_SKILL_PARSER_H
#define AGENT_ENGINE_SKILLS_SKILL_PARSER_H

#include "skill_types.h"
#include <string>
#include <utility>
#include <vector>

namespace agent_engine {

/**
 * @brief Parses SKILL.md files with YAML frontmatter
 *
 * Format:
 * ---
 * name: skill-name
 * description: What it does
 * when_to_use: When to invoke this skill
 * model: haiku
 * paths: src/**, test/**
 * ---
 *
 * # Markdown content here
 */
class SkillParser {
public:
    /**
     * @brief Parse a SKILL.md file content
     * @param content Raw file content
     * @return Pair of (frontmatter, markdown_content)
     */
    static std::pair<SkillFrontmatter, std::string> parse(const std::string& content);

    /**
     * @brief Parse YAML frontmatter string into structured data
     * Uses simple key: value parsing (no heavy YAML library needed)
     * @param yaml_text Text between --- delimiters
     * @return Parsed frontmatter data
     */
    static SkillFrontmatter parseFrontmatter(const std::string& yamlText);

    /**
     * @brief Extract a single field value from frontmatter text
     * @param frontmatter Text between --- delimiters
     * @param field_name Field to extract (e.g., "name", "description")
     * @return Field value, or empty string if not found
     */
    static std::string extractField(const std::string& frontmatter, const std::string& fieldName);

    /**
     * @brief Split paths string into vector
     * Handles comma-separated and brace expansion: "src/**, test/*.{ts,tsx}"
     * @param paths_str Comma-separated path patterns
     * @return Vector of individual patterns
     */
    static std::vector<std::string> parsePaths(const std::string& pathsStr);

private:
    static constexpr std::string_view FRONTMATTER_DELIMITER = "---";

    /**
     * @brief Expand brace patterns in a string
     * Example: "src/*.{ts,tsx}" -> ["src/*.ts", "src/*.tsx"]
     */
    static std::vector<std::string> expandBraces(const std::string& pattern);

    /**
     * @brief Trim whitespace from string
     */
    static std::string trim(const std::string& str);

    /**
     * @brief Remove quotes from a string if present
     */
    static std::string unquote(const std::string& str);
};

} // namespace agent_engine

#endif // AGENT_ENGINE_SKILLS_SKILL_PARSER_H
