#include "agent_engine/tools/file_tools.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <filesystem>

namespace agent_engine {

using json = nlohmann::json;

// ============================================================================
// ReadTool Implementation
// ============================================================================

Tool::Info ReadTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "path": {
                "type": "string",
                "description": "Absolute or relative path to the file to read"
            },
            "offset": {
                "type": "integer",
                "description": "Optional line number to start reading from (1-based)",
                "minimum": 1
            },
            "limit": {
                "type": "integer",
                "description": "Optional maximum number of lines to read",
                "minimum": 1
            }
        },
        "required": ["path"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

Future<ToolResult> ReadTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    try {
        // Parse input JSON
        json input = json::parse(input_json);

        if (!input.contains("path") || !input["path"].is_string()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Missing or invalid 'path' parameter";
            future.set(result);
            return future;
        }

        std::string path = input["path"].get<std::string>();
        int offset = input.contains("offset") ? input["offset"].get<int>() : 0;
        int limit = input.contains("limit") ? input["limit"].get<int>() : 0;

        LOG_INFO("AgentEngine", "[ReadTool] Reading file: " << path);

        // Check if file exists
        if (!std::filesystem::exists(path)) {
            ToolResult result;
            result.success = false;
            result.error_message = "File not found: " + path;
            future.set(result);
            return future;
        }

        // Check if it's a regular file
        if (!std::filesystem::is_regular_file(path)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Path is not a regular file: " + path;
            future.set(result);
            return future;
        }

        // Read file content
        std::ifstream file(path);
        if (!file.is_open()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Failed to open file: " + path;
            future.set(result);
            return future;
        }

        std::string content;
        std::string line;

        // Handle offset and limit
        int currentLine = 1;

        if (offset > 0 || limit > 0) {
            // Read with offset/limit
            while (std::getline(file, line)) {
                if (offset > 0 && currentLine < offset) {
                    currentLine++;
                    continue;
                }
                if (limit > 0 && (currentLine - offset) >= limit) {
                    break;
                }
                content += line + "\n";
                currentLine++;
            }
        } else {
            // Read entire file
            content.assign(std::istreambuf_iterator<char>(file),
                          std::istreambuf_iterator<char>());
        }

        file.close();

        ToolResult result;
        result.success = true;
        result.result = content;
        future.set(result);

        LOG_INFO("AgentEngine", "[ReadTool] Successfully read file: " << path);

    } catch (const json::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("JSON parse error: ") + e.what();
        future.set(result);
    } catch (const std::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("File read error: ") + e.what();
        future.set(result);
    }

    return future;
}

// ============================================================================
// WriteTool Implementation
// ============================================================================

Tool::Info WriteTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "path": {
                "type": "string",
                "description": "Absolute or relative path to the file to write"
            },
            "content": {
                "type": "string",
                "description": "Content to write to the file"
            },
            "create_directories": {
                "type": "boolean",
                "description": "Create parent directories if they don't exist",
                "default": false
            }
        },
        "required": ["path", "content"]
    })json";
    info.required_permission = PermissionLevel::READ_WRITE;
    info.requires_user_confirmation = true;
    return info;
}

Future<ToolResult> WriteTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    try {
        // Parse input JSON
        json input = json::parse(input_json);

        if (!input.contains("path") || !input["path"].is_string()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Missing or invalid 'path' parameter";
            future.set(result);
            return future;
        }

        if (!input.contains("content") || !input["content"].is_string()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Missing or invalid 'content' parameter";
            future.set(result);
            return future;
        }

        std::string path = input["path"].get<std::string>();
        std::string content = input["content"].get<std::string>();
        bool createDirs = input.contains("create_directories") &&
                          input["create_directories"].get<bool>();

        LOG_INFO("AgentEngine", "[WriteTool] Writing file: " << path);

        // Create parent directories if requested
        if (createDirs) {
            std::filesystem::path file_path(path);
            std::filesystem::path parentDir = file_path.parent_path();

            if (!parentDir.empty() && !std::filesystem::exists(parentDir)) {
                try {
                    std::filesystem::create_directories(parentDir);
                    LOG_INFO("AgentEngine", "[WriteTool] Created directories: " << parentDir.string());
                } catch (const std::exception& e) {
                    ToolResult result;
                    result.success = false;
                    result.error_message = std::string("Failed to create directories: ") + e.what();
                    future.set(result);
                    return future;
                }
            }
        }

        // Write file
        std::ofstream file(path);
        if (!file.is_open()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Failed to open file for writing: " + path;
            future.set(result);
            return future;
        }

        file << content;
        file.close();

        ToolResult result;
        result.success = true;
        result.result = "Successfully wrote " + std::to_string(content.size()) + " bytes to " + path;
        future.set(result);

        LOG_INFO("AgentEngine", "[WriteTool] Successfully wrote file: " << path);

    } catch (const json::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("JSON parse error: ") + e.what();
        future.set(result);
    } catch (const std::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("File write error: ") + e.what();
        future.set(result);
    }

    return future;
}

// ============================================================================
// ListDirectoryTool Implementation
// ============================================================================

Tool::Info ListDirectoryTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "path": {
                "type": "string",
                "description": "Absolute or relative path to the directory to list"
            },
            "recursive": {
                "type": "boolean",
                "description": "List recursively (include subdirectories)",
                "default": false
            },
            "include_hidden": {
                "type": "boolean",
                "description": "Include hidden files (starting with .)",
                "default": false
            }
        },
        "required": ["path"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

Future<ToolResult> ListDirectoryTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    try {
        // Parse input JSON
        json input = json::parse(input_json);

        if (!input.contains("path") || !input["path"].is_string()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Missing or invalid 'path' parameter";
            future.set(result);
            return future;
        }

        std::string path = input["path"].get<std::string>();
        bool recursive = input.contains("recursive") && input["recursive"].get<bool>();
        bool includeHidden = input.contains("include_hidden") && input["include_hidden"].get<bool>();

        LOG_INFO("AgentEngine", "[ListDirectoryTool] Listing directory: " << path);

        // Check if directory exists
        if (!std::filesystem::exists(path)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Directory not found: " + path;
            future.set(result);
            return future;
        }

        // Check if it's a directory
        if (!std::filesystem::is_directory(path)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Path is not a directory: " + path;
            future.set(result);
            return future;
        }

        // Build result JSON
        json resultJson = json::array();
        std::filesystem::path dirPath(path);

        if (recursive) {
            // Recursive listing
            auto iterator = includeHidden ?
                std::filesystem::recursive_directory_iterator(dirPath) :
                std::filesystem::recursive_directory_iterator(
                    dirPath,
                    std::filesystem::directory_options::skip_permission_denied);

            for (const auto& entry : iterator) {
                // Skip hidden files if not requested
                if (!includeHidden) {
                    std::string filename = entry.path().filename().string();
                    if (!filename.empty() && filename[0] == '.') {
                        continue;
                    }
                }

                json item;
                item["path"] = entry.path().string();
                item["is_directory"] = entry.is_directory();
                item["is_regular_file"] = entry.is_regular_file();

                if (entry.is_regular_file()) {
                    try {
                        item["size"] = std::filesystem::file_size(entry.path());
                    } catch (...) {
                        item["size"] = nullptr;
                    }
                }

                resultJson.push_back(item);
            }
        } else {
            // Non-recursive listing
            auto iterator = includeHidden ?
                std::filesystem::directory_iterator(dirPath) :
                std::filesystem::directory_iterator(
                    dirPath,
                    std::filesystem::directory_options::skip_permission_denied);

            for (const auto& entry : iterator) {
                // Skip hidden files if not requested
                if (!includeHidden) {
                    std::string filename = entry.path().filename().string();
                    if (!filename.empty() && filename[0] == '.') {
                        continue;
                    }
                }

                json item;
                item["path"] = entry.path().string();
                item["name"] = entry.path().filename().string();
                item["is_directory"] = entry.is_directory();
                item["is_regular_file"] = entry.is_regular_file();

                if (entry.is_regular_file()) {
                    try {
                        item["size"] = std::filesystem::file_size(entry.path());
                    } catch (...) {
                        item["size"] = nullptr;
                    }
                }

                resultJson.push_back(item);
            }
        }

        ToolResult result;
        result.success = true;
        result.result = resultJson.dump(2);  // Pretty print with 2 spaces
        future.set(result);

        LOG_INFO("AgentEngine", "[ListDirectoryTool] Successfully listed directory: " << path);

    } catch (const json::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("JSON parse error: ") + e.what();
        future.set(result);
    } catch (const std::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("Directory listing error: ") + e.what();
        future.set(result);
    }

    return future;
}

} // namespace agent_engine
