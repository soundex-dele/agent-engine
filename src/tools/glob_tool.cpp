#include "agent_engine/tools/glob_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <regex>
#include <chrono>
#include <algorithm>

namespace agent_engine {

using json = nlohmann::json;

GlobTool::Info GlobTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "pattern": {
                "type": "string",
                "description": "The glob pattern to match files against"
            },
            "path": {
                "type": "string",
                "description": "The directory to search in. If not specified, the current working directory will be used."
            }
        },
        "required": ["pattern"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

std::string GlobTool::globToRegex(const std::string& pattern) {
    std::string regexStr;
    regexStr.reserve(pattern.size() * 2);

    for (size_t i = 0; i < pattern.size(); ++i) {
        char c = pattern[i];

        switch (c) {
            case '*':
                // Check for double asterisk (match any directory)
                if (i + 1 < pattern.size() && pattern[i + 1] == '*') {
                    regexStr += ".*";
                    ++i;  // Skip next *
                } else {
                    regexStr += "[^/\\]*";  // Match anything except path separator
                }
                break;
            case '?':
                regexStr += "[^/\\]?";  // Match single character except separator
                break;
            case '.':
            case '^':
            case '$':
            case '+':
            case '(':
            case ')':
            case '[':
            case ']':
            case '{':
            case '}':
            case '\\':
                regexStr += '\\';
                regexStr += c;
                break;
            default:
                regexStr += c;
                break;
        }
    }

    return regexStr;
}

bool GlobTool::matchesGlob(const std::filesystem::path& path, const std::string& pattern) {
    // Convert path to string
    std::string pathStr = path.string();

    // Normalize path separators to forward slash for matching
    std::replace(pathStr.begin(), pathStr.end(), '\\', '/');

    // Handle different pattern types
    std::string regexPattern = globToRegex(pattern);

    try {
        std::regex re(regexPattern, std::regex::ECMAScript | std::regex::icase);
        return std::regex_search(pathStr, re);
    } catch (const std::regex_error&) {
        return false;
    }
}

std::string GlobTool::getCurrentWorkingDirectory() {
    try {
        return std::filesystem::current_path().string();
    } catch (...) {
        return ".";
    }
}

Future<ToolResult> GlobTool::execute(const std::string& input_json) {
    Future<ToolResult> future;
    auto start_time = std::chrono::steady_clock::now();

    try {
        // Parse input
        json input = json::parse(input_json);

        if (!input.contains("pattern") || !input["pattern"].is_string()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Missing or invalid 'pattern' parameter";
            future.set(result);
            return future;
        }

        std::string pattern = input["pattern"].get<std::string>();
        std::string searchPath = input.contains("path") && input["path"].is_string()
            ? input["path"].get<std::string>()
            : getCurrentWorkingDirectory();

        LOG_INFO("AgentEngine", "[GlobTool] Searching for pattern: " << pattern << " in " << searchPath);

        // Validate search path
        if (!std::filesystem::exists(searchPath)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Directory not found: " + searchPath;
            future.set(result);
            return future;
        }

        if (!std::filesystem::is_directory(searchPath)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Path is not a directory: " + searchPath;
            future.set(result);
            return future;
        }

        // Collect matching files with their modification times
        std::vector<std::pair<std::filesystem::path, std::filesystem::file_time_type>> matches;

        try {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(
                searchPath,
                std::filesystem::directory_options::skip_permission_denied)) {

                if (!entry.is_regular_file()) {
                    continue;
                }

                // Get relative path from search directory
                std::filesystem::path relativePath = std::filesystem::relative(entry.path(), searchPath);

                // Check if matches pattern
                if (matchesGlob(relativePath, pattern)) {
                    auto ftime = entry.last_write_time();
                    matches.emplace_back(entry.path(), ftime);
                }

                // Early termination if we have enough results
                if (matches.size() > static_cast<size_t>(MAX_RESULTS) + 10) {
                    break;
                }
            }
        } catch (const std::filesystem::filesystem_error& e) {
            LOG_WARN("AgentEngine", "[GlobTool] Filesystem error during iteration: " << e.what());
            // Continue with partial results
        }

        // Sort by modification time (most recent first)
        std::sort(matches.begin(), matches.end(),
            [](const auto& a, const auto& b) {
                return a.second > b.second;
            });

        // Limit results
        bool truncated = matches.size() > MAX_RESULTS;
        if (truncated) {
            matches.resize(MAX_RESULTS);
        }

        // Build output
        GlobOutput output;
        output.num_files = static_cast<int>(matches.size());
        output.truncated = truncated;

        for (const auto& [path, _] : matches) {
            output.filenames.push_back(path.string());
        }

        // Calculate duration
        auto endTime = std::chrono::steady_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(endTime - start_time);
        output.duration_ms = duration.count();

        // Success
        ToolResult result;
        result.success = true;
        result.result = json(output).dump();
        future.set(result);

        LOG_INFO("AgentEngine", "[GlobTool] Found " << output.num_files << " files in " << output.duration_ms << "ms");

    } catch (const json::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("JSON parse error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[GlobTool] JSON error: " << e.what());
    } catch (const std::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("Execution error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[GlobTool] Error: " << e.what());
    }

    return future;
}

} // namespace agent_engine
