#ifndef AGENT_ENGINE_TOOLS_WEB_SEARCH_TOOL_H
#define AGENT_ENGINE_TOOLS_WEB_SEARCH_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <memory>

namespace agent_engine {

/**
 * @brief Tool for web search
 *
 * Following TypeScript WebSearchTool pattern from Claude Code.
 * Performs web searches using configurable search providers.
 *
 * Features:
 * - Web search via HTTP API
 * - Result caching to avoid duplicate searches
 * - Configurable search providers
 * - Domain filtering (allow/block)
 */
class WebSearchTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "WebSearch";
    static constexpr const char* TOOL_DESCRIPTION = "Search the web for current information. Use this when you need information beyond your training data cutoff.";

    WebSearchTool();
    ~WebSearchTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing search query
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

    /**
     * @brief Set API key for search provider
     * @param api_key API key
     */
    void setApiKey(const std::string& api_key);

private:
    /**
     * @brief Perform web search
     * @param query Search query string
     * @param allowed_domains Optional list of allowed domains
     * @param blocked_domains Optional list of blocked domains
     * @return Search results as formatted string
     */
    std::string performSearch(
        const std::string& query,
        const std::vector<std::string>& allowedDomains,
        const std::vector<std::string>& blocked_domains
    );

    /**
     * @brief Format search results as markdown
     * @param results Raw search results JSON
     * @return Formatted markdown string
     */
    std::string formatResults(const std::string& results) const;

    /**
     * @brief Check cache for previous search
     * @param query Search query
     * @return Cached results or empty string
     */
    std::string checkCache(const std::string& query) const;

    /**
     * @brief Update cache with search results
     * @param query Search query
     * @param results Search results
     */
    void updateCache(const std::string& query, const std::string& results);

    std::string m_apiKey;
    std::string m_searchProviderUrl;  // Default: DuckDuckGo or similar

    // Simple in-memory cache
    struct CacheEntry {
        std::string query;
        std::string results;
        std::chrono::system_clock::time_point timestamp;
    };
    std::vector<CacheEntry> m_cache;
    static constexpr size_t MAX_CACHE_SIZE = 100;
    static constexpr std::chrono::seconds CACHE_TTL{300};  // 5 minutes
    mutable std::mutex m_cacheMutex;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_WEB_SEARCH_TOOL_H
