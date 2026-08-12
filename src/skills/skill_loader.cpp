#include "agent_engine/skills/skill_loader.h"
#include "agent_engine/skills/skill_parser.h"
#include "utils/logger.h"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace agent_engine {

std::optional<std::string> SkillLoader::readFile(const std::string& file_path) {
    std::ifstream file(file_path, std::ios::binary);
    if (!file.is_open()) {
        return std::nullopt;
    }

    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

bool SkillLoader::isSkillDirectory(const std::string& path) {
    namespace fs = std::filesystem;

    try {
        if (!fs::exists(path) || !fs::is_directory(path)) {
            return false;
        }

        std::string skillFile = path;
        if (!skillFile.empty() && skillFile.back() != '/' && skillFile.back() != '\\') {
            skillFile += '/';
        }
        skillFile += SKILL_FILENAME;

        return fs::exists(skillFile) && fs::is_regular_file(skillFile);
    } catch (...) {
        return false;
    }
}

std::optional<SkillInfo> SkillLoader::loadSkill(const std::string& skillDir) {
    namespace fs = std::filesystem;

    try {
        if (!isSkillDirectory(skillDir)) {
            return std::nullopt;
        }

        LOG_INFO("SkillLoader", "Loading skill from directory: " << skillDir);

        // Build SKILL.md path
        std::string skillFile = skillDir;
        if (!skillFile.empty() && skillFile.back() != '/' && skillFile.back() != '\\') {
            skillFile += '/';
        }
        skillFile += SKILL_FILENAME;

        // Read file content
        auto content = readFile(skillFile);
        if (!content) {
            LOG_WARN("SkillLoader", "Failed to read skill file: " << skillFile);
            return std::nullopt;
        }

        // Parse frontmatter and markdown
        auto [frontmatter, markdown] = SkillParser::parse(*content);

        // Build SkillInfo
        SkillInfo info;

        // Name: use frontmatter or directory name
        if (frontmatter.name && !frontmatter.name->empty()) {
            info.name = *frontmatter.name;
        } else {
            // Use directory name as skill name
            info.name = fs::path(skillDir).filename().string();
        }

        // Description: required field
        if (frontmatter.description) {
            info.description = *frontmatter.description;
        } else {
            // Generate default description from first line of markdown
            size_t firstLineEnd = markdown.find('\n');
            std::string firstLine = firstLineEnd != std::string::npos
                ? markdown.substr(0, firstLineEnd)
                : markdown;

            // Remove markdown heading markers
            size_t contentStart = firstLine.find_first_not_of("# \t");
            if (contentStart != std::string::npos) {
                info.description = firstLine.substr(contentStart);
            } else {
                info.description = "Skill: " + info.name;
            }
        }

        // Optional fields
        info.when_to_use = frontmatter.when_to_use;
        info.model = frontmatter.model;
        info.version = frontmatter.version;
        info.user_invocable = frontmatter.user_invocable.value_or(true);

        // Parse paths
        if (frontmatter.paths) {
            info.paths = SkillParser::parsePaths(*frontmatter.paths);
        }

        // Content and base directory
        info.content = markdown;
        info.base_directory = fs::absolute(skillDir).string();
        info.source = SkillInfo::Source::FILESYSTEM;

        LOG_INFO("SkillLoader", "Successfully loaded skill '" << info.name << "'");
        return info;

    } catch (const std::exception& e) {
        LOG_ERROR("SkillLoader", "Exception loading skill from " << skillDir << ": " << e.what());
        return std::nullopt;
    } catch (...) {
        LOG_ERROR("SkillLoader", "Unknown exception loading skill from " << skillDir);
        return std::nullopt;
    }
}

std::vector<SkillInfo> SkillLoader::loadFromDirectory(const std::string& basePath) {
    namespace fs = std::filesystem;
    std::vector<SkillInfo> skills;

    LOG_INFO("SkillLoader", "Scanning directory for skills: " << basePath);

    try {
        if (!fs::exists(basePath) || !fs::is_directory(basePath)) {
            LOG_WARN("SkillLoader", "Directory does not exist or is not a directory: " << basePath);
            return skills;
        }

        for (const auto& entry : fs::directory_iterator(basePath)) {
            if (!entry.is_directory()) {
                continue;
            }

            auto skill = loadSkill(entry.path().string());
            if (skill) {
                skills.push_back(std::move(*skill));
            }
        }
    } catch (const std::exception& e) {
        LOG_ERROR("SkillLoader", "Exception scanning directory " << basePath << ": " << e.what());
    } catch (...) {
        LOG_ERROR("SkillLoader", "Unknown exception scanning directory: " << basePath);
    }

    LOG_INFO("SkillLoader", "Found " << skills.size() << " skills in " << basePath);
    return skills;
}

} // namespace agent_engine
