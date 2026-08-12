#ifndef AGENT_ENGINE_TOOLS_EDIT_TOOL_H
#define AGENT_ENGINE_TOOLS_EDIT_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <filesystem>

namespace agent_engine {

/**
 * @brief Tool for performing surgical file edits
 *
 * Following TypeScript FileEditTool pattern from Claude Code.
 * Replaces exact string matches in files.
 *
 * Features:
 * - Exact string matching (old_string must be unique unless replace_all)
 * - Supports multi-line replacements
 * - Line number tracking for error messages
 * - Must read file first (tracked by engine)
 */
class EditTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "Edit";
    static constexpr const char* TOOL_DESCRIPTION =
        "Performs exact string replacements in files.\n"
        "Usage:\n"
        "- You must use your Read tool at least once in the conversation before editing.\n"
        "- The edit will FAIL if old_string is not unique in the file (unless replace_all).\n"
        "- NEVER replace with content that includes placeholders or TODOs.";

    EditTool() = default;
    ~EditTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing file_path, old_string, new_string
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

private:
    /**
     * @brief Find all occurrences of old_string in content
     * @param content File content
     * @param old_string String to find
     * @return Vector of positions
     */
    static std::vector<size_t> findAllOccurrences(const std::string& content,
                                                   const std::string& old_string);

    /**
     * @brief Get line number for a position in content
     * @param content File content
     * @param pos Position in content
     * @return Line number (1-based)
     */
    static int getLineNumber(const std::string& content, size_t pos);

    /**
     * @brief Read file content
     * @param path File path
     * @param content Output content
     * @return true on success
     */
    static bool readFile(const std::filesystem::path& path, std::string& content);

    /**
     * @brief Write file content
     * @param path File path
     * @param content Content to write
     * @return true on success
     */
    static bool writeFile(const std::filesystem::path& path, const std::string& content);
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_EDIT_TOOL_H
