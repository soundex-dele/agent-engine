#ifndef AGENT_ENGINE_TOOLS_GREP_TOOL_H
#define AGENT_ENGINE_TOOLS_GREP_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <filesystem>
#include <regex>

namespace agent_engine {

/**
 * @brief Tool for searching file contents using regex patterns
 *
 * Following TypeScript GrepTool pattern from Claude Code.
 * A powerful search tool built on regex.
 *
 * Features:
 * - Supports full regex syntax
 * - Filter files by glob pattern or file type
 * - Multiple output modes: content, files_with_matches, count
 * - Case-insensitive and multiline options
 */
class GrepTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "Grep";
    static constexpr const char* TOOL_DESCRIPTION =
        "Search file contents using regex patterns. Use for finding text in code.\n"
        "Supports filtering by glob pattern or file type.\n"
        "Multiple output modes: content, files_with_matches, count.";

    GrepTool() = default;
    ~GrepTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing pattern and options
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

private:
    /**
     * @brief Get file extensions for a given type
     * @param type File type (js, py, rust, etc.)
     * @return Vector of extensions
     */
    static std::vector<std::string> getExtensionsForType(const std::string& type);

    /**
     * @brief Check if file matches type filter
     * @param path File path
     * @param type File type
     * @param glob Glob pattern
     * @return true if matches
     */
    static bool matchesFileFilter(const std::filesystem::path& path,
                                  const std::optional<std::string>& type,
                                  const std::optional<std::string>& glob);

    /**
     * @brief Search a single file
     * @param path File path
     * @param regex Compiled regex
     * @param input Search options
     * @param output Output to populate
     * @param head_limit Remaining result limit
     */
    static void searchFile(const std::filesystem::path& path,
                          const std::regex& re,
                          const GrepInput& input,
                          GrepOutput& output,
                          int& head_limit);

    /**
     * @brief Get current working directory
     */
    static std::string getCurrentWorkingDirectory();

    static constexpr int DEFAULT_HEAD_LIMIT = 250;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_GREP_TOOL_H
