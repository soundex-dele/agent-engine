#ifndef AGENT_ENGINE_TOOLS_GLOB_TOOL_H
#define AGENT_ENGINE_TOOLS_GLOB_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <filesystem>

namespace agent_engine {

/**
 * @brief Tool for finding files by glob pattern
 *
 * Following TypeScript GlobTool pattern from Claude Code.
 * Fast file pattern matching using filesystem iterator.
 *
 * Features:
 * - Supports glob patterns like "*.cpp" or "src/*.ts" (recursive with **)
 * - Searches from specified directory (default: current working directory)
 * - Returns files sorted by modification time
 * - Limits results to 100 files
 */
class GlobTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "Glob";
    static constexpr const char* TOOL_DESCRIPTION =
        "Find files by glob pattern. Use for searching files matching a pattern.\n"
        "Supports patterns like *.cpp, src/**/*.ts, etc.\n"
        "Returns up to 100 files sorted by modification time.";

    GlobTool() = default;
    ~GlobTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing pattern and optional path
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

private:
    /**
     * @brief Convert glob pattern to regex
     * @param pattern Glob pattern (e.g., recursive wildcard patterns)
     * @return Regex pattern string
     */
    static std::string globToRegex(const std::string& pattern);

    /**
     * @brief Check if path matches glob pattern
     * @param path Path to check
     * @param pattern Glob pattern
     * @return true if matches
     */
    static bool matchesGlob(const std::filesystem::path& path, const std::string& pattern);

    /**
     * @brief Get current working directory
     */
    static std::string getCurrentWorkingDirectory();

    static constexpr int MAX_RESULTS = 100;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_GLOB_TOOL_H
