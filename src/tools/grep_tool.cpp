#include "agent_engine/tools/grep_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>

namespace agent_engine {

using json = nlohmann::json;

GrepTool::Info GrepTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "pattern": {
                "type": "string",
                "description": "The regular expression pattern to search for"
            },
            "path": {
                "type": "string",
                "description": "File or directory to search in. Defaults to current working directory."
            },
            "glob": {
                "type": "string",
                "description": "Glob pattern to filter files (e.g., \"*.js\")"
            },
            "type": {
                "type": "string",
                "description": "File type to search (js, py, rust, go, java, etc.)"
            },
            "output_mode": {
                "type": "string",
                "enum": ["content", "files_with_matches", "count"],
                "description": "Output mode. Default: files_with_matches"
            },
            "case_insensitive": {
                "type": "boolean",
                "default": false,
                "description": "Case insensitive search"
            },
            "multiline": {
                "type": "boolean",
                "default": false,
                "description": "Enable multiline mode"
            },
            "head_limit": {
                "type": "integer",
                "description": "Maximum number of results"
            }
        },
        "required": ["pattern"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

std::vector<std::string> GrepTool::getExtensionsForType(const std::string& type) {
    static const std::map<std::string, std::vector<std::string>> typeExtensions = {
        {"js", {".js", ".jsx", ".mjs", ".cjs"}},
        {"ts", {".ts", ".tsx"}},
        {"py", {".py", ".pyw", ".pyi"}},
        {"rust", {".rs"}},
        {"go", {".go"}},
        {"java", {".java"}},
        {"cpp", {".cpp", ".cc", ".cxx", ".hpp", ".hh", ".hxx", ".h"}},
        {"c", {".c", ".h"}},
        {"cs", {".cs"}},
        {"rb", {".rb", ".rake"}},
        {"php", {".php"}},
        {"swift", {".swift"}},
        {"kt", {".kt", ".kts"}},
        {"scala", {".scala", ".sc"}},
        {"rs", {".rs"}},
        {"lua", {".lua"}},
        {"sh", {".sh", ".bash", ".zsh"}},
        {"json", {".json"}},
        {"yaml", {".yaml", ".yml"}},
        {"xml", {".xml", ".xsl", ".xslt"}},
        {"html", {".html", ".htm", ".xhtml"}},
        {"css", {".css", ".scss", ".sass", ".less"}},
        {"md", {".md", ".markdown"}},
        {"txt", {".txt", ".text"}},
    };

    auto it = typeExtensions.find(type);
    if (it != typeExtensions.end()) {
        return it->second;
    }

    // Default: treat type as extension
    return {"." + type};
}

bool GrepTool::matchesFileFilter(const std::filesystem::path& path,
                                  const std::optional<std::string>& type,
                                  const std::optional<std::string>& glob) {
    std::string ext = path.extension().string();

    // Check type filter
    if (type) {
        auto extensions = getExtensionsForType(*type);
        bool matches = false;
        for (const auto& e : extensions) {
            if (ext == e) {
                matches = true;
                break;
            }
        }
        if (!matches) {
            return false;
        }
    }

    // Check glob filter
    if (glob) {
        // Simple glob matching - just check extension for patterns like "*.js"
        if (glob->substr(0, 2) == "*.") {
            std::string globExt = glob->substr(1);  // Get ".js" from "*.js"
            if (ext != globExt) {
                return false;
            }
        }
    }

    return true;
}

void GrepTool::searchFile(const std::filesystem::path& path,
                          const std::regex& re,
                          const GrepInput& input,
                          GrepOutput& output,
                          int& head_limit) {
    if (head_limit <= 0) return;

    std::ifstream file(path);
    if (!file.is_open()) {
        return;
    }

    std::string line;
    int line_number = 0;
    bool fileHasMatch = false;
    int matchCount = 0;

    while (std::getline(file, line)) {
        line_number++;

        try {
            if (std::regex_search(line, re)) {
                fileHasMatch = true;
                matchCount++;

                // For "content" mode, add the match
                if (input.output_mode.value_or("files_with_matches") == "content" && head_limit > 0) {
                    GrepMatch match;
                    match.file_path = path.string();
                    match.line_number = line_number;
                    match.line_content = line;
                    output.matches.push_back(match);
                    head_limit--;

                    if (head_limit <= 0) {
                        break;
                    }
                }
            }
        } catch (const std::regex_error&) {
            // Skip lines with regex errors
            continue;
        }
    }

    file.close();

    // For "files_with_matches" mode, add the file if it has matches
    if (fileHasMatch && input.output_mode.value_or("files_with_matches") == "files_with_matches") {
        output.files.push_back(path.string());
    }

    // For "count" mode, add to total count
    if (input.output_mode.value_or("files_with_matches") == "count") {
        output.count += matchCount;
    }
}

std::string GrepTool::getCurrentWorkingDirectory() {
    try {
        return std::filesystem::current_path().string();
    } catch (...) {
        return ".";
    }
}

Future<ToolResult> GrepTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    try {
        // Parse input
        json input = json::parse(input_json);
        GrepInput grepInput = input.get<GrepInput>();

        if (grepInput.pattern.empty()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Pattern cannot be empty";
            future.set(result);
            return future;
        }

        // Set defaults
        std::string output_mode = grepInput.output_mode.value_or("files_with_matches");
        int head_limit = grepInput.head_limit.value_or(DEFAULT_HEAD_LIMIT);

        LOG_INFO("AgentEngine", "[GrepTool] Searching for pattern: " << grepInput.pattern
             << " mode: " << output_mode);

        // Determine search path
        std::string searchPath = grepInput.path.value_or(getCurrentWorkingDirectory());

        // Compile regex
        auto flags = std::regex::ECMAScript;
        if (grepInput.case_insensitive) {
            flags |= std::regex::icase;
        }
        std::regex re(grepInput.pattern, flags);

        // Initialize output
        GrepOutput output;
        output.output_mode_used = output_mode;

        // Check if search path is a file or directory
        if (std::filesystem::is_regular_file(searchPath)) {
            // Search single file
            searchFile(searchPath, re, grepInput, output, head_limit);
        } else if (std::filesystem::is_directory(searchPath)) {
            // Search directory recursively
            try {
                for (const auto& entry : std::filesystem::recursive_directory_iterator(
                    searchPath,
                    std::filesystem::directory_options::skip_permission_denied)) {

                    if (!entry.is_regular_file()) {
                        continue;
                    }

                    // Check file filter
                    if (!matchesFileFilter(entry.path(), grepInput.type, grepInput.glob)) {
                        continue;
                    }

                    // Skip binary files by checking extension
                    std::string ext = entry.path().extension().string();
                    if (ext == ".exe" || ext == ".dll" || ext == ".so" || ext == ".dylib" ||
                        ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".gif" ||
                        ext == ".pdf" || ext == ".zip" || ext == ".tar" || ext == ".gz") {
                        continue;
                    }

                    searchFile(entry.path(), re, grepInput, output, head_limit);

                    // Limit for files_with_matches mode
                    if (output_mode == "files_with_matches" &&
                        static_cast<int>(output.files.size()) >= head_limit) {
                        break;
                    }
                }
            } catch (const std::filesystem::filesystem_error& e) {
                LOG_WARN("AgentEngine", "[GrepTool] Filesystem error: " << e.what());
            }
        } else {
            ToolResult result;
            result.success = false;
            result.error_message = "Path not found: " + searchPath;
            future.set(result);
            return future;
        }

        // Success
        ToolResult result;
        result.success = true;
        result.result = json(output).dump();
        future.set(result);

        if (output_mode == "content") {
            LOG_INFO("AgentEngine", "[GrepTool] Found " << output.matches.size() << " matches");
        } else if (output_mode == "files_with_matches") {
            LOG_INFO("AgentEngine", "[GrepTool] Found matches in " << output.files.size() << " files");
        } else {
            LOG_INFO("AgentEngine", "[GrepTool] Found " << output.count << " total matches");
        }

    } catch (const json::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("JSON parse error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[GrepTool] JSON error: " << e.what());
    } catch (const std::regex_error& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("Invalid regex pattern: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[GrepTool] Regex error: " << e.what());
    } catch (const std::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("Execution error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[GrepTool] Error: " << e.what());
    }

    return future;
}

} // namespace agent_engine
