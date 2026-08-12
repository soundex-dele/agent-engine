#include "agent_engine/tools/web_fetch_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <sstream>
#include <regex>

namespace agent_engine {

// ============================================================================
// Constructor/Destructor
// ============================================================================

WebFetchTool::WebFetchTool()
    : m_defaultTimeout(20)
{
    LOG_INFO("AgentEngine", "WebFetchTool: Initialized");
}

// ============================================================================
// Tool Interface
// ============================================================================

Tool::Info WebFetchTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "url": {
                "type": "string",
                "description": "The URL to fetch"
            },
            "timeout": {
                "type": "integer",
                "description": "Request timeout in seconds (default: 20)"
            },
            "retain_images": {
                "type": "boolean",
                "description": "Whether to retain images (default: false)"
            }
        },
        "required": ["url"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

Future<ToolResult> WebFetchTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    ToolResult result;
    result.success = false;
    result.tool_name = "WebFetch";

    try {
        // Parse input JSON
        nlohmann::json input = nlohmann::json::parse(input_json);

        std::string url = input.value("url", "");
        if (url.empty()) {
            result.success = false;
            result.error_message = "Missing required parameter: 'url'";
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        // Validate URL
        if (!isValidUrl(url)) {
            result.success = false;
            result.error_message = "Invalid URL: " + url;
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        int timeout = input.value("timeout", m_defaultTimeout);
        bool retain_images = input.value("retain_images", false);

        LOG_INFO("AgentEngine", "WebFetchTool: Fetching URL: " << url);

        // Fetch content
        std::string content = fetchContent(url, timeout, retain_images);

        result.success = true;
        result.result = content;

        LOG_INFO("AgentEngine", "WebFetchTool: Successfully fetched URL: " << url);

    } catch (const nlohmann::json::parse_error& e) {
        result.success = false;
        result.error_message = "JSON parse error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "WebFetchTool: " << result.error_message);
    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = "Error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "WebFetchTool: " << result.error_message);
    }

    future.set(result);
    return future;
}

// ============================================================================
// Public Methods
// ============================================================================

void WebFetchTool::setTimeout(int timeout_seconds) {
    m_defaultTimeout = timeout_seconds;
    LOG_INFO("AgentEngine", "WebFetchTool: Timeout set to " << timeout_seconds << " seconds");
}

// ============================================================================
// Private Methods
// ============================================================================

std::string WebFetchTool::fetchContent(
    const std::string& url,
    int timeout_seconds,
    bool retain_images
) {
    // TODO: Implement actual web fetch using libcurl or similar
    // For now, return a placeholder response

    std::ostringstream result;

    result << "# Content from: " << url << "\n\n";
    result << "Note: Web fetch is not yet fully implemented.\n";
    result << "To enable web fetch, configure libcurl and implement HTTP requests.\n\n";

    result << "## Configuration\n\n";
    result << "To use web fetch:\n";
    result << "1. Ensure libcurl is available\n";
    result << "2. Implement HTTP GET request using libcurl\n";
    result << "3. Parse HTML response and convert to Markdown\n";
    result << "4. Handle images based on retain_images parameter\n\n";

    result << "## URL Information\n\n";
    result << "- URL: " << url << "\n";
    result << "- Timeout: " << timeout_seconds << " seconds\n";
    result << "- Retain images: " << (retain_images ? "Yes" : "No") << "\n";

    return result.str();
}

std::string WebFetchTool::htmlToMarkdown(const std::string& html) const {
    // TODO: Implement proper HTML to Markdown conversion
    // For now, do basic conversions

    std::string markdown = html;

    // Basic HTML tag removal (simplified)
    markdown = std::regex_replace(markdown, std::regex("<script[^>]*>.*?</script>"), "");
    markdown = std::regex_replace(markdown, std::regex("<style[^>]*>.*?</style>"), "");
    markdown = std::regex_replace(markdown, std::regex("<[^>]+>"), "");

    // Clean up whitespace
    markdown = std::regex_replace(markdown, std::regex("\\s+"), " ");
    markdown = std::regex_replace(markdown, std::regex("^\\s+|\\s+$"), "");

    return markdown;
}

bool WebFetchTool::isValidUrl(const std::string& url) const {
    // Basic URL validation
    std::regex urlRegex(
        R"(^https?://[a-zA-Z0-9\-._~:/?#\[\]@!$&'()*+,;=]+$)"
    );
    return std::regex_match(url, urlRegex);
}

} // namespace agent_engine
