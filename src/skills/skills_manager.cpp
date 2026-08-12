#include "agent_engine/skills/skills_manager.h"
#include "agent_engine/skills/skill_loader.h"
#include "agent_engine/skills/skill_parser.h"
#include "agent_engine/skills/bundled_skills.h"
#include "utils/logger.h"
#include <sstream>
#include <regex>

namespace agent_engine {

SkillsManager::SkillsManager() = default;

size_t SkillsManager::loadFromDirectory(const std::string& path) {
    LOG_INFO("SkillsManager", "Loading skills from directory: " << path);
    auto skills = SkillLoader::loadFromDirectory(path);

    std::lock_guard<std::mutex> lock(m_mutex);
    size_t loaded = 0;

    for (auto& skill : skills) {
        LOG_INFO("SkillsManager", "Loaded skill '" << skill.name << "' (description: " << skill.description << ")");
        m_skills[skill.name] = std::make_shared<SkillInfo>(skill);
        loaded++;
    }

    LOG_INFO("SkillsManager", "Loaded " << loaded << " skills from " << path);
    return loaded;
}

void SkillsManager::registerBundledSkill(const SkillInfo& skill) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_skills[skill.name] = std::make_shared<SkillInfo>(skill);
}

void SkillsManager::registerBundledSkill(const std::string& name, const BundledSkillDefinition& def) {
    LOG_INFO("SkillsManager", "Registering bundled skill: " << name);
    SkillInfo skill;
    skill.name = name;
    skill.description = def.description;
    skill.content = def.content;
    skill.when_to_use = def.when_to_use;
    skill.model = def.model;
    skill.user_invocable = def.user_invocable;
    skill.source = SkillInfo::Source::BUNDLED;

    registerBundledSkill(skill);
}

void SkillsManager::registerBundledSkill(const std::string& name, const std::string& content) {
    // Parse content (may include frontmatter)
    auto [frontmatter, markdown] = SkillParser::parse(content);

    SkillInfo skill;
    skill.name = frontmatter.name.value_or(name);
    skill.description = frontmatter.description.value_or("Bundled skill: " + skill.name);
    skill.content = markdown;
    skill.when_to_use = frontmatter.when_to_use;
    skill.model = frontmatter.model;
    skill.version = frontmatter.version;
    skill.user_invocable = frontmatter.user_invocable.value_or(true);
    skill.source = SkillInfo::Source::BUNDLED;

    if (frontmatter.paths) {
        skill.paths = SkillParser::parsePaths(*frontmatter.paths);
    }

    registerBundledSkill(skill);
}

void SkillsManager::loadBundledSkills() {
    LOG_INFO("SkillsManager", "Loading bundled skills");
    const auto& bundled = BundledSkillRegistry::instance().getSkills();
    LOG_INFO("SkillsManager", "Found " << bundled.size() << " bundled skills in registry");

    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& [name, def] : bundled) {
        SkillInfo skill;
        skill.name = name;
        skill.description = def.description;
        skill.content = def.content;
        skill.when_to_use = def.when_to_use;
        skill.model = def.model;
        skill.user_invocable = def.user_invocable;
        skill.source = SkillInfo::Source::BUNDLED;

        m_skills[name] = std::make_shared<SkillInfo>(std::move(skill));
        LOG_INFO("SkillsManager", "Registered bundled skill '" << name << "'");
    }
}

void SkillsManager::clear() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_skills.clear();
}

std::shared_ptr<SkillInfo> SkillsManager::getSkill(const std::string& name) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_skills.find(name);
    return it != m_skills.end() ? it->second : nullptr;
}

bool SkillsManager::hasSkill(const std::string& name) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_skills.find(name) != m_skills.end();
}

std::vector<std::shared_ptr<SkillInfo>> SkillsManager::listSkills() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::shared_ptr<SkillInfo>> result;
    result.reserve(m_skills.size());

    for (const auto& [name, skill] : m_skills) {
        result.push_back(skill);
    }

    return result;
}

std::vector<std::string> SkillsManager::listSkillNames() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> names;
    names.reserve(m_skills.size());

    for (const auto& [name, skill] : m_skills) {
        names.push_back(name);
    }

    return names;
}

size_t SkillsManager::size() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_skills.size();
}

std::string SkillsManager::globToRegex(const std::string& pattern) const {
    std::string regex;
    regex.reserve(pattern.size() * 2);

    for (size_t i = 0; i < pattern.size(); ++i) {
        char c = pattern[i];

        // Check for **
        if (c == '*' && i + 1 < pattern.size() && pattern[i + 1] == '*') {
            regex += ".*";
            ++i;  // Skip next *
        }
        // Single * (match anything except /)
        else if (c == '*') {
            regex += "[^/]*";
        }
        // Escape regex special chars
        else if (c == '.' || c == '^' || c == '$' || c == '+' ||
                 c == '?' || c == '(' || c == ')' || c == '[' ||
                 c == ']' || c == '{' || c == '}' || c == '|') {
            regex += '\\';
            regex += c;
        }
        else {
            regex += c;
        }
    }

    return regex;
}

bool SkillsManager::matchesPath(const std::string& pattern, const std::string& path) const {
    // Convert glob to regex
    std::string regexStr = globToRegex(pattern);

    try {
        // Match from start of path
        std::regex re("^" + regexStr, std::regex::ECMAScript);
        return std::regex_search(path, re);
    } catch (...) {
        return false;
    }
}

std::vector<std::shared_ptr<SkillInfo>> SkillsManager::getSkillsForPath(const std::string& file_path) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::shared_ptr<SkillInfo>> result;

    for (const auto& [name, skill] : m_skills) {
        // If skill has no paths, it applies to all files
        if (skill->paths.empty()) {
            continue;  // Not a conditional skill
        }

        // Check if file matches any path pattern
        for (const auto& pattern : skill->paths) {
            if (matchesPath(pattern, file_path)) {
                result.push_back(skill);
                break;  // Don't add same skill twice
            }
        }
    }

    return result;
}

std::string SkillsManager::buildSystemPrompt(const std::vector<std::string>& skill_names) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::ostringstream oss;

    LOG_INFO("SkillsManager", "buildSystemPrompt called with " << skill_names.size() << " specific skills");

    if (skill_names.empty()) {
        // Include all user-invocable skills (description only)
        int userInvocableCount = 0;
        for (const auto& [name, skill] : m_skills) {
            if (skill->user_invocable) {
                userInvocableCount++;
                oss << "- " << skill->name << ": " << skill->description << "\n";
            }
        }
        LOG_INFO("SkillsManager", "Built system prompt with " << userInvocableCount << " user-invocable skills (descriptions only)");
    } else {
        // Include specified skills (description only)
        int foundCount = 0;
        for (const auto& name : skill_names) {
            auto it = m_skills.find(name);
            if (it != m_skills.end()) {
                foundCount++;
                oss << "- " << it->second->name << ": " << it->second->description << "\n";
            } else {
                LOG_WARN("SkillsManager", "Skill not found: " << name);
            }
        }
        LOG_INFO("SkillsManager", "Built system prompt with " << foundCount << " of " << skill_names.size() << " requested skills (descriptions only)");
    }

    return oss.str();
}

std::string SkillsManager::buildSystemPrompt(
    std::function<bool(const SkillInfo&)> filter
) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::ostringstream oss;

    int matchedCount = 0;
    for (const auto& [name, skill] : m_skills) {
        if (filter(*skill)) {
            matchedCount++;
            oss << "- " << skill->name << ": " << skill->description << "\n";
        }
    }

    LOG_INFO("SkillsManager", "Built system prompt with filter: " << matchedCount << " skills matched (descriptions only)");
    return oss.str();
}

} // namespace agent_engine
