#ifndef AGENT_ENGINE_TOOLS_BASH_TOOL_H
#define AGENT_ENGINE_TOOLS_BASH_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <memory>
#include <functional>

namespace agent_engine {

/**
 * @brief Platform-specific command executor interface
 */
class PlatformExecutor {
public:
    virtual ~PlatformExecutor() = default;

    /**
     * @brief Execute a command and capture output
     * @param command Command to execute
     * @param timeout_ms Timeout in milliseconds
     * @param stdout_output Captured stdout
     * @param stderr_output Captured stderr
     * @param exit_code Process exit code
     * @param timed_out Whether the command timed out
     * @return true on successful execution
     */
    virtual bool execute(const std::string& command,
                        int timeout_ms,
                        std::string& stdoutOutput,
                        std::string& stderrOutput,
                        int& exit_code,
                        bool& timed_out,
                        bool& cancelled,
                        std::function<bool()> isCancelled = {}) = 0;

    /**
     * @brief Get the platform-specific shell command
     */
    virtual std::string getShellCommand(const std::string& command) = 0;
};

/**
 * @brief Tool for executing shell commands
 *
 * Following TypeScript BashTool pattern from Claude Code.
 * Executes commands in the shell with timeout and output capture.
 *
 * Features:
 * - Command execution with timeout
 * - Stdout/stderr capture
 * - Output truncation for large results
 * - Background execution support (via async)
 */
class BashTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "Bash";
    static constexpr const char* TOOL_DESCRIPTION =
        "Run shell commands. Use for executing commands, running scripts, or performing system operations.\n"
        "Features:\n"
        "- Captures stdout and stderr\n"
        "- Supports timeout and background execution\n"
        "- Truncates large output (max 30k characters)\n"
        "- Working directory can be set";

    BashTool();
    ~BashTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing command and options
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;
    Future<ToolResult> executeWithContext(
        const std::string& input_json,
        const ToolExecutionContext& context) override;

    /**
     * @brief Set working directory for commands
     * @param cwd Working directory path
     */
    void setWorkingDirectory(const std::string& cwd);

private:
    Future<ToolResult> executeImpl(
        const std::string& input_json,
        const ToolExecutionContext& context);
    /**
     * @brief Truncate output if it exceeds limit
     * @param output Output to truncate
     * @param max_size Maximum size in characters
     * @return Truncated output
     */
    static std::string truncateOutput(const std::string& output, size_t maxSize);

    std::unique_ptr<PlatformExecutor> m_executor;
    std::string m_workingDirectory;

    static constexpr int DEFAULT_TIMEOUT_MS = 120000;  // 2 minutes
    static constexpr int MAX_TIMEOUT_MS = 600000;       // 10 minutes
    static constexpr size_t MAX_OUTPUT_SIZE = 30000;    // 30k characters
};

// Platform-specific implementations

#ifdef _WIN32
/**
 * @brief Windows implementation using CreateProcess
 */
class WindowsExecutor : public PlatformExecutor {
public:
    bool execute(const std::string& command,
                int timeout_ms,
                std::string& stdoutOutput,
                std::string& stderrOutput,
                int& exit_code,
                bool& timed_out,
                bool& cancelled,
                std::function<bool()> isCancelled = {}) override;

    std::string getShellCommand(const std::string& command) override;
};
#else
/**
 * @brief Unix implementation using fork/exec or popen
 */
class UnixExecutor : public PlatformExecutor {
public:
    bool execute(const std::string& command,
                int timeout_ms,
                std::string& stdoutOutput,
                std::string& stderrOutput,
                int& exit_code,
                bool& timed_out,
                bool& cancelled,
                std::function<bool()> isCancelled = {}) override;

    std::string getShellCommand(const std::string& command) override;
};
#endif

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_BASH_TOOL_H
