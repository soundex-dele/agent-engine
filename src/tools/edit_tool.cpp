#include "agent_engine/tools/edit_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <sstream>

namespace agent_engine {

using json = nlohmann::json;

EditTool::Info EditTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "file_path": {
                "type": "string",
                "description": "The absolute path to the file to modify"
            },
            "old_string": {
                "type": "string",
                "description": "The text to replace. Must match exactly, including whitespace."
            },
            "new_string": {
                "type": "string",
                "description": "The text to replace it with"
            },
            "replace_all": {
                "type": "boolean",
                "default": false,
                "description": "Replace all occurrences of old_string"
            }
        },
        "required": ["file_path", "old_string", "new_string"]
    })json";
    info.required_permission = PermissionLevel::READ_WRITE;
    info.requires_user_confirmation = true;
    return info;
}

std::vector<size_t> EditTool::findAllOccurrences(const std::string& content,
                                                   const std::string& old_string) {
    std::vector<size_t> positions;
    size_t pos = 0;

    while (pos < content.size()) {
        size_t found = content.find(old_string, pos);
        if (found == std::string::npos) {
            break;
        }
        positions.push_back(found);
        pos = found + 1;
    }

    return positions;
}

int EditTool::getLineNumber(const std::string& content, size_t pos) {
    int line = 1;
    for (size_t i = 0; i < pos && i < content.size(); ++i) {
        if (content[i] == '\n') {
            line++;
        }
    }
    return line;
}

bool EditTool::readFile(const std::filesystem::path& path, std::string& content) {
    try {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open()) {
            return false;
        }

        content.assign(std::istreambuf_iterator<char>(file),
                      std::istreambuf_iterator<char>());
        file.close();
        return true;
    } catch (...) {
        return false;
    }
}

bool EditTool::writeFile(const std::filesystem::path& path, const std::string& content) {
    try {
        std::ofstream file(path, std::ios::binary);
        if (!file.is_open()) {
            return false;
        }

        file << content;
        file.close();
        return true;
    } catch (...) {
        return false;
    }
}

Future<ToolResult> EditTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    try {
        // Parse input
        json input = json::parse(input_json);
        EditInput editInput = input.get<EditInput>();

        // Validate input
        if (editInput.file_path.empty()) {
            ToolResult result;
            result.success = false;
            result.error_message = "file_path cannot be empty";
            future.set(result);
            return future;
        }

        if (editInput.old_string.empty()) {
            ToolResult result;
            result.success = false;
            result.error_message = "old_string cannot be empty";
            future.set(result);
            return future;
        }

        LOG_INFO("AgentEngine", "[EditTool] Editing file: " << editInput.file_path);

        // Check file exists
        std::filesystem::path file_path(editInput.file_path);
        if (!std::filesystem::exists(file_path)) {
            ToolResult result;
            result.success = false;
            result.error_message = "File not found: " + editInput.file_path;
            future.set(result);
            return future;
        }

        if (!std::filesystem::is_regular_file(file_path)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Path is not a regular file: " + editInput.file_path;
            future.set(result);
            return future;
        }

        // Read file content
        std::string content;
        if (!readFile(file_path, content)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Failed to read file: " + editInput.file_path;
            future.set(result);
            return future;
        }

        // Find all occurrences
        auto positions = findAllOccurrences(content, editInput.old_string);

        if (positions.empty()) {
            ToolResult result;
            result.success = false;
            result.error_message = "old_string not found in file: " + editInput.file_path;
            future.set(result);
            LOG_ERROR("AgentEngine", "[EditTool] old_string not found");
            return future;
        }

        // Check uniqueness if not replace_all
        if (!editInput.replace_all && positions.size() > 1) {
            int line1 = getLineNumber(content, positions[0]);
            int line2 = getLineNumber(content, positions[1]);
            std::ostringstream oss;
            oss << "old_string appears " << positions.size() << " times in file. "
                << "First at line " << line1 << ", second at line " << line2 << ". "
                << "Set replace_all to true to replace all occurrences.";
            ToolResult result;
            result.success = false;
            result.error_message = oss.str();
            future.set(result);
            LOG_ERROR("AgentEngine", "[EditTool] Multiple occurrences found: " << positions.size());
            return future;
        }

        // Perform replacement
        std::string newContent;
        if (editInput.replace_all) {
            // Replace all occurrences
            newContent = content;
            size_t offset = 0;
            for (size_t pos : positions) {
                size_t adjustedPos = pos + offset;
                newContent.replace(adjustedPos,
                                   editInput.old_string.size(),
                                   editInput.new_string);
                offset += editInput.new_string.size() - editInput.old_string.size();
            }
        } else {
            // Replace single occurrence
            newContent = content;
            newContent.replace(positions[0],
                               editInput.old_string.size(),
                               editInput.new_string);
        }

        // Write back
        if (!writeFile(file_path, newContent)) {
            ToolResult result;
            result.success = false;
            result.error_message = "Failed to write file: " + editInput.file_path;
            future.set(result);
            return future;
        }

        // Success
        int replacements = editInput.replace_all ? static_cast<int>(positions.size()) : 1;
        std::ostringstream oss;
        oss << "Successfully replaced " << replacements << " occurrence(s) in " << editInput.file_path;

        ToolResult result;
        result.success = true;
        result.result = oss.str();
        future.set(result);

        LOG_INFO("AgentEngine", "[EditTool] " << oss.str());

    } catch (const json::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("JSON parse error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[EditTool] JSON error: " << e.what());
    } catch (const std::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("Execution error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[EditTool] Error: " << e.what());
    }

    return future;
}

} // namespace agent_engine
