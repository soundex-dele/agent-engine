#ifndef AGENT_ENGINE_TOOLS_WEB_FETCH_TOOL_H
#define AGENT_ENGINE_TOOLS_WEB_FETCH_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <memory>

namespace agent_engine {

/**
 * @brief Tool for fetching web content
 *
 * Following TypeScript WebFetchTool pattern from Claude Code.
 * Fetches and converts URLs to readable content.
 *
 * Features:
 * - HTTP GET requests to fetch web pages
 * - HTML to Markdown conversion
 * - Configurable timeout
 * - Optional image retention
 */
class WebFetchTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "WebFetch";
    static constexpr const char* TOOL_DESCRIPTION = "Fetch and convert a URL to readable content. Use this to read web pages.";

    WebFetchTool();
    ~WebFetchTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing URL
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

    /**
     * @brief Set default timeout for requests
     * @param timeout_seconds Timeout in seconds
     */
    void setTimeout(int timeout_seconds);

private:
    /**
     * @brief Fetch content from URL
     * @param url URL to fetch
     * @param timeout_seconds Request timeout
     * @param retain_images Whether to retain images
     * @return Fetched and processed content
     */
    std::string fetchContent(
        const std::string& url,
        int timeout_seconds,
        bool retain_images
    );

    /**
     * @brief Convert HTML to Markdown
     * @param html HTML content
     * @return Markdown content
     */
    std::string htmlToMarkdown(const std::string& html) const;

    /**
     * @brief Validate URL
     * @param url URL to validate
     * @return true if valid
     */
    bool isValidUrl(const std::string& url) const;

    int m_defaultTimeout;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_WEB_FETCH_TOOL_H
