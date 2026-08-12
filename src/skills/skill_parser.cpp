#include "agent_engine/skills/skill_parser.h"
#include "utils/logger.h"
#include <regex>
#include <sstream>
#include <algorithm>

namespace agent_engine {

std::string SkillParser::trim(const std::string& str) {
    size_t start = str.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";

    size_t end = str.find_last_not_of(" \t\r\n");
    return str.substr(start, end - start + 1);
}

std::string SkillParser::unquote(const std::string& str) {
    if (str.length() >= 2) {
        if ((str.front() == '"' && str.back() == '"') ||
            (str.front() == '\'' && str.back() == '\'')) {
            return str.substr(1, str.length() - 2);
        }
    }
    return str;
}

std::string SkillParser::extractField(const std::string& frontmatter, const std::string& fieldName) {
    // Build regex pattern: field_name: value
    // Match field at line start or after whitespace
    std::string patternStr = R"((?:^|\n)[ \t]*)" + fieldName + R"([ \t]*:[ \t]*)";
    std::regex pattern(patternStr);

    std::smatch match;
    if (!std::regex_search(frontmatter, match, pattern)) {
        return "";
    }

    // Find value start position
    size_t valueStart = match.position() + match.length();

    // Extract value until end of line
    size_t valueEnd = frontmatter.find('\n', valueStart);
    if (valueEnd == std::string::npos) {
        valueEnd = frontmatter.length();
    }

    std::string value = frontmatter.substr(valueStart, valueEnd - valueStart);
    value = trim(value);
    value = unquote(value);

    return value;
}

SkillFrontmatter SkillParser::parseFrontmatter(const std::string& yamlText) {
    SkillFrontmatter fm;

    // Extract each field
    std::string nameVal = extractField(yamlText, "name");
    if (!nameVal.empty()) fm.name = nameVal;

    std::string descVal = extractField(yamlText, "description");
    if (!descVal.empty()) fm.description = descVal;

    std::string whenVal = extractField(yamlText, "when_to_use");
    if (!whenVal.empty()) fm.when_to_use = whenVal;

    std::string modelVal = extractField(yamlText, "model");
    if (!modelVal.empty()) fm.model = modelVal;

    std::string versionVal = extractField(yamlText, "version");
    if (!versionVal.empty()) fm.version = versionVal;

    std::string pathsVal = extractField(yamlText, "paths");
    if (!pathsVal.empty()) fm.paths = pathsVal;

    std::string invocableVal = extractField(yamlText, "user_invocable");
    if (!invocableVal.empty()) {
        fm.user_invocable = (invocableVal == "true" || invocableVal == "yes");
    }

    return fm;
}

std::pair<SkillFrontmatter, std::string> SkillParser::parse(const std::string& content) {
    // Find frontmatter delimiters
    std::string delimiter(FRONTMATTER_DELIMITER);

    size_t firstDelim = content.find(delimiter);
    if (firstDelim == std::string::npos) {
        // No frontmatter found
        LOG_DEBUG("SkillParser", "No frontmatter delimiters found, treating entire content as markdown");
        return {SkillFrontmatter{}, content};
    }

    size_t firstDelimEnd = firstDelim + delimiter.length();

    // Skip newline after delimiter
    if (firstDelimEnd < content.length() && content[firstDelimEnd] == '\n') {
        firstDelimEnd++;
    } else if (firstDelimEnd + 1 < content.length() &&
               content[firstDelimEnd] == '\r' && content[firstDelimEnd + 1] == '\n') {
        firstDelimEnd += 2;
    }

    size_t secondDelim = content.find(delimiter, firstDelimEnd);
    if (secondDelim == std::string::npos) {
        // Only one delimiter - treat entire content as markdown
        LOG_DEBUG("SkillParser", "Only one frontmatter delimiter found, treating as markdown");
        return {SkillFrontmatter{}, content};
    }

    // Extract frontmatter text
    std::string frontmatterText = content.substr(firstDelimEnd, secondDelim - firstDelimEnd);

    // Find end of second delimiter
    size_t contentStart = secondDelim + delimiter.length();

    // Skip newline after second delimiter
    if (contentStart < content.length() && content[contentStart] == '\n') {
        contentStart++;
    } else if (contentStart + 1 < content.length() &&
               content[contentStart] == '\r' && content[contentStart + 1] == '\n') {
        contentStart += 2;
    }

    // Extract markdown content
    std::string markdownContent = content.substr(contentStart);

    // Parse frontmatter
    SkillFrontmatter frontmatter = parseFrontmatter(frontmatterText);

    LOG_DEBUG("SkillParser", "Parsed frontmatter: name=" << (frontmatter.name ? *frontmatter.name : "none")
        << ", description=" << (frontmatter.description ? frontmatter.description->substr(0, 30) + "..." : "none"));

    return {frontmatter, markdownContent};
}

std::vector<std::string> SkillParser::expandBraces(const std::string& pattern) {
    // Find first brace group: {a,b}
    size_t braceStart = pattern.find('{');
    if (braceStart == std::string::npos) {
        return {pattern};
    }

    size_t braceEnd = pattern.find('}', braceStart);
    if (braceEnd == std::string::npos) {
        return {pattern};
    }

    // Extract parts
    std::string prefix = pattern.substr(0, braceStart);
    std::string suffix = pattern.substr(braceEnd + 1);
    std::string alternativesStr = pattern.substr(braceStart + 1, braceEnd - braceStart - 1);

    // Split alternatives by comma
    std::vector<std::string> alternatives;
    std::stringstream ss(alternativesStr);
    std::string item;
    while (std::getline(ss, item, ',')) {
        std::string alt = trim(item);
        if (!alt.empty()) {
            alternatives.push_back(alt);
        }
    }

    // Combine each alternative with prefix and suffix
    std::vector<std::string> result;
    for (const auto& alt : alternatives) {
        std::string combined = prefix + alt + suffix;
        // Recursively expand any remaining braces
        auto expanded = expandBraces(combined);
        result.insert(result.end(), expanded.begin(), expanded.end());
    }

    return result;
}

std::vector<std::string> SkillParser::parsePaths(const std::string& pathsStr) {
    std::vector<std::string> result;

    // Split by comma while respecting braces
    std::vector<std::string> parts;
    std::string current;
    int braceDepth = 0;

    for (char c : pathsStr) {
        if (c == '{') {
            braceDepth++;
            current += c;
        } else if (c == '}') {
            braceDepth--;
            current += c;
        } else if (c == ',' && braceDepth == 0) {
            std::string trimmed = trim(current);
            if (!trimmed.empty()) {
                parts.push_back(trimmed);
            }
            current.clear();
        } else {
            current += c;
        }
    }

    // Add last part
    std::string trimmed = trim(current);
    if (!trimmed.empty()) {
        parts.push_back(trimmed);
    }

    // Expand braces in each part
    for (const auto& part : parts) {
        auto expanded = expandBraces(part);
        result.insert(result.end(), expanded.begin(), expanded.end());
    }

    return result;
}

} // namespace agent_engine
