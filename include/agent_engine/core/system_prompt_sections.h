#ifndef AGENT_ENGINE_CORE_SYSTEM_PROMPT_SECTIONS_H
#define AGENT_ENGINE_CORE_SYSTEM_PROMPT_SECTIONS_H

#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <optional>

namespace agent_engine {

/**
 * @brief System prompt section types
 * Following Claude Code's systemPromptSection pattern
 */
enum class SectionType {
    STATIC,      // Cacheable across sessions (global scope)
    DYNAMIC,     // Session-specific, recomputed each turn
    VOLATILE     // Breaks cache when changed (use sparingly)
};

/**
 * @brief A single system prompt section
 * Following TS systemPromptSection() and DANGEROUS_uncachedSystemPromptSection() pattern
 */
class SystemPromptSection {
public:
    using ComputeFn = std::function<std::string()>;

    SystemPromptSection(
        const std::string& name,
        ComputeFn compute,
        SectionType type = SectionType::STATIC
    );

    /**
     * @brief Get the section content
     * @return The computed content, or empty string if null
     */
    std::string get() const;

    /**
     * @brief Check if this section breaks the cache
     */
    bool isCacheBreaking() const { return m_type == SectionType::VOLATILE; }

    /**
     * @brief Get section name
     */
    const std::string& name() const { return m_name; }

    /**
     * @brief Get section type
     */
    SectionType type() const { return m_type; }

    /**
     * @brief Force recomputation (clears cached value)
     */
    void invalidate();

private:
    std::string m_name;
    ComputeFn m_compute;
    SectionType m_type;
    mutable std::optional<std::string> m_cachedValue;
    mutable std::mutex m_mutex;
};

/**
 * @brief System prompt section cache
 * Following TS getSystemPromptSectionCache / setSystemPromptSectionCacheEntry pattern
 */
class SystemPromptSectionCache {
public:
    static SystemPromptSectionCache& instance();

    /**
     * @brief Get cached value for a section
     */
    std::optional<std::string> get(const std::string& name) const;

    /**
     * @brief Set cached value for a section
     */
    void set(const std::string& name, const std::string& value);

    /**
     * @brief Clear all cache entries
     */
    void clear();

    /**
     * @brief Check if cache has entry
     */
    bool has(const std::string& name) const;

private:
    SystemPromptSectionCache() = default;
    mutable std::mutex m_mutex;
    std::unordered_map<std::string, std::string> m_cache;
};

/**
 * @brief Builder for system prompts with sections
 * Following TS getSystemPrompt() and resolveSystemPromptSections() pattern
 */
class SystemPromptBuilder {
public:
    SystemPromptBuilder() = default;

    /**
     * @brief Add a static section (cacheable)
     */
    SystemPromptBuilder& addStatic(
        const std::string& name,
        SystemPromptSection::ComputeFn compute
    );

    /**
     * @brief Add a dynamic section (session-specific)
     */
    SystemPromptBuilder& addDynamic(
        const std::string& name,
        SystemPromptSection::ComputeFn compute
    );

    /**
     * @brief Add a volatile section (cache-breaking, use sparingly)
     */
    SystemPromptBuilder& addVolatile(
        const std::string& name,
        SystemPromptSection::ComputeFn compute,
        const std::string& reason
    );

    /**
     * @brief Add a static section directly (string literal)
     */
    SystemPromptBuilder& addStaticString(
        const std::string& name,
        const std::string& content
    );

    /**
     * @brief Build the final system prompt
     * @return Combined system prompt string
     */
    std::string build() const;

    /**
     * @brief Clear all section caches
     */
    static void clearAllCaches();

    /**
     * @brief Get the boundary marker (for cache splitting)
     */
    static const char* DYNAMIC_BOUNDARY() {
        return "__SYSTEM_PROMPT_DYNAMIC_BOUNDARY__";
    }

private:
    std::vector<std::shared_ptr<SystemPromptSection>> m_sections;
};

/**
 * @brief Predefined system prompt section content generators
 * Following TS prompts.ts pattern
 */
namespace SystemPromptSections {

    /**
     * @brief Simple intro section
     * Following TS getSimpleIntroSection()
     */
    std::string getSimpleIntro();

    /**
     * @brief System section with basic instructions
     * Following TS getSimpleSystemSection()
     */
    std::string getSystem();

    /**
     * @brief Doing tasks section
     * Following TS getSimpleDoingTasksSection()
     */
    std::string getDoingTasks();

    /**
     * @brief Executing actions with care section
     * Following TS getActionsSection()
     */
    std::string getExecutingActionsWithCare();

    /**
     * @brief Using your tools section
     * Following TS getUsingYourToolsSection()
     * @param enabled_tools Set of enabled tool names
     */
    std::string getUsingYourTools(const std::vector<std::string>& enabledTools);

    /**
     * @brief Tone and style section
     * Following TS getSimpleToneAndStyleSection()
     */
    std::string getToneAndStyle();

    /**
     * @brief Output efficiency section
     * Following TS getOutputEfficiencySection()
     */
    std::string getOutputEfficiency();

    /**
     * @brief System reminders section
     * Following TS getSystemRemindersSection()
     */
    std::string getSystemReminders();

    /**
     * @brief Hooks section
     * Following TS getHooksSection()
     */
    std::string getHooks();

    /**
     * @brief Environment information section
     * Following TS computeSimpleEnvInfo()
     * @param cwd Current working directory
     * @param is_git Whether in git repository
     * @param platform OS platform
     * @param model_id Model identifier
     */
    std::string getEnvironment(
        const std::string& cwd,
        bool isGit,
        const std::string& platform,
        const std::string& modelId
    );

    /**
     * @brief Language preference section
     * Following TS getLanguageSection()
     * @param language Language code (e.g., "zh-CN", "en-US")
     */
    std::string getLanguage(const std::string& language);

    /**
     * @brief Output style section
     * Following TS getOutputStyleSection()
     * @param style_name Name of the output style
     * @param style_prompt Style-specific prompt
     */
    std::string getOutputStyle(const std::string& styleName, const std::string& stylePrompt);

    /**
     * @brief Function Result Clearing section
     * Following TS getFunctionResultClearingSection()
     * @param enabled Whether FRC is enabled
     * @param keep_recent Number of recent results to keep
     */
    std::string getFunctionResultClearing(bool enabled, int keepRecent);

    /**
     * @brief Summarize tool results section
     * Following TS SUMMARIZE_TOOL_RESULTS_SECTION
     */
    std::string getSummarizeToolResults();

} // namespace SystemPromptSections

/**
 * @brief Helper function to prepend bullets to items
 * Following TS prependBullets()
 */
std::vector<std::string> prependBullets(const std::vector<std::string>& items);

/**
 * @brief Helper to join items with newlines
 */
std::string joinWithNewlines(const std::vector<std::string>& items, const std::string& prefix = "");

} // namespace agent_engine

#endif // AGENT_ENGINE_CORE_SYSTEM_PROMPT_SECTIONS_H
