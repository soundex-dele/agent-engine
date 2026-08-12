#include "agent_engine/tools/web_search_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <sstream>
#include <algorithm>
#include <chrono>

namespace agent_engine {

// ============================================================================
// Constructor/Destructor
// ============================================================================

WebSearchTool::WebSearchTool()
    : m_searchProviderUrl("https://api.duckduckgo.com/")
{
    LOG_INFO("AgentEngine", "WebSearchTool: Initialized");
}

// ============================================================================
// Tool Interface
// ============================================================================

Tool::Info WebSearchTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "query": {
                "type": "string",
                "description": "The search query to execute"
            },
            "allowed_domains": {
                "type": "array",
                "items": {"type": "string"},
                "description": "Only include results from these domains"
            },
            "blocked_domains": {
                "type": "array",
                "items": {"type": "string"},
                "description": "Exclude results from these domains"
            }
        },
        "required": ["query"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

Future<ToolResult> WebSearchTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    ToolResult result;
    result.success = false;
    result.tool_name = "WebSearch";

    try {
        // Parse input JSON
        nlohmann::json input = nlohmann::json::parse(input_json);

        std::string query = input.value("query", "");
        if (query.empty()) {
            result.success = false;
            result.error_message = "Missing required parameter: 'query'";
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        // Extract domain filters
        std::vector<std::string> allowedDomains;
        std::vector<std::string> blocked_domains;

        if (input.contains("allowed_domains") && input["allowed_domains"].is_array()) {
            for (const auto& domain : input["allowed_domains"]) {
                allowedDomains.push_back(domain.get<std::string>());
            }
        }

        if (input.contains("blocked_domains") && input["blocked_domains"].is_array()) {
            for (const auto& domain : input["blocked_domains"]) {
                blocked_domains.push_back(domain.get<std::string>());
            }
        }

        LOG_INFO("AgentEngine", "WebSearchTool: Searching for: " << query);

        // Check cache first
        std::string cached = checkCache(query);
        if (!cached.empty()) {
            LOG_INFO("AgentEngine", "WebSearchTool: Cache hit for query: " << query);
            result.success = true;
            result.result = cached;
            future.set(result);
            return future;
        }

        // Perform search
        std::string searchResults = performSearch(query, allowedDomains, blocked_domains);

        // Update cache
        updateCache(query, searchResults);

        result.success = true;
        result.result = searchResults;

        LOG_INFO("AgentEngine", "WebSearchTool: Search completed for: " << query);

    } catch (const nlohmann::json::parse_error& e) {
        result.success = false;
        result.error_message = "JSON parse error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "WebSearchTool: " << result.error_message);
    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = "Error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "WebSearchTool: " << result.error_message);
    }

    future.set(result);
    return future;
}

// ============================================================================
// Public Methods
// ============================================================================

void WebSearchTool::setApiKey(const std::string& api_key) {
    m_apiKey = api_key;
    LOG_INFO("AgentEngine", "WebSearchTool: API key set");
}

// ============================================================================
// Private Methods
// ============================================================================

std::string WebSearchTool::performSearch(
    const std::string& query,
    const std::vector<std::string>& allowedDomains,
    const std::vector<std::string>& blocked_domains
) {
    // TODO: Implement actual web search using libcurl or similar
    // For now, return a placeholder response

    std::ostringstream result;

    result << "# Search Results for: " << query << "\n\n";
    result << "Note: Web search is not yet fully implemented.\n";
    result << "To enable web search, configure an API key for a search provider.\n\n";

    result << "## Configuration\n\n";
    result << "To use web search:\n";
    result << "1. Set an API key using `setApiKey()`\n";
    result << "2. Configure the search provider URL if needed\n";
    result << "3. Ensure network access is available\n\n";

    return result.str();
}

std::string WebSearchTool::formatResults(const std::string& results) const {
    // Parse the raw results and format as markdown
    try {
        nlohmann::json jsonResults = nlohmann::json::parse(results);

        std::ostringstream output;

        if (jsonResults.contains("results") && jsonResults["results"].is_array()) {
            for (const auto& item : jsonResults["results"]) {
                std::string title = item.value("title", "Untitled");
                std::string url = item.value("url", "");
                std::string snippet = item.value("snippet", "");

                output << "## [" << title << "](" << url << ")\n\n";
                output << snippet << "\n\n";
            }
        }

        return output.str();
    } catch (...) {
        return results;  // Return as-is if parsing fails
    }
}

std::string WebSearchTool::checkCache(const std::string& query) const {
    std::lock_guard<std::mutex> lock(m_cacheMutex);

    auto now = std::chrono::system_clock::now();

    for (const auto& entry : m_cache) {
        if (entry.query == query) {
            auto age = std::chrono::duration_cast<std::chrono::seconds>(
                now - entry.timestamp
            );
            if (age < CACHE_TTL) {
                return entry.results;
            }
        }
    }

    return "";
}

void WebSearchTool::updateCache(const std::string& query, const std::string& results) {
    std::lock_guard<std::mutex> lock(m_cacheMutex);

    // Remove old entry for same query if exists
    m_cache.erase(
        std::remove_if(m_cache.begin(), m_cache.end(),
            [&query](const CacheEntry& e) { return e.query == query; }),
        m_cache.end()
    );

    // Add new entry
    CacheEntry entry;
    entry.query = query;
    entry.results = results;
    entry.timestamp = std::chrono::system_clock::now();
    m_cache.push_back(entry);

    // Enforce cache size limit
    if (m_cache.size() > MAX_CACHE_SIZE) {
        m_cache.erase(m_cache.begin());  // Remove oldest entry
    }
}

} // namespace agent_engine
