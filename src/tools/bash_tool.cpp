#include "agent_engine/tools/bash_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <sstream>
#include <algorithm>
#include <array>
#include <thread>
#include <condition_variable>
#include <memory>

namespace agent_engine {

using json = nlohmann::json;

// ============================================================================
// BashTool Implementation
// ============================================================================

BashTool::BashTool() {
#ifdef _WIN32
    m_executor = std::make_unique<WindowsExecutor>();
#else
    m_executor = std::make_unique<UnixExecutor>();
#endif
    LOG_INFO("AgentEngine", "[BashTool] Initialized");
}

BashTool::Info BashTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "command": {
                "type": "string",
                "description": "The command to execute"
            },
            "timeout": {
                "type": "integer",
                "description": "Optional timeout in milliseconds (max 600000)",
                "minimum": 1,
                "maximum": 600000
            },
            "description": {
                "type": "string",
                "description": "Clear, concise description of what this command does in active voice"
            }
        },
        "required": ["command"]
    })json";
    info.required_permission = PermissionLevel::EXECUTION;
    info.requires_user_confirmation = true;
    return info;
}

void BashTool::setWorkingDirectory(const std::string& cwd) {
    m_workingDirectory = cwd;
}

std::string BashTool::truncateOutput(const std::string& output, size_t maxSize) {
    if (output.size() <= maxSize) {
        return output;
    }

    return output.substr(0, maxSize) + "\n... [output truncated, " +
           std::to_string(output.size() - maxSize) + " more characters]";
}

Future<ToolResult> BashTool::execute(const std::string& input_json) {
    return executeImpl(input_json, ToolExecutionContext{});
}

Future<ToolResult> BashTool::executeWithContext(
    const std::string& input_json,
    const ToolExecutionContext& context) {
    return executeImpl(input_json, context);
}

Future<ToolResult> BashTool::executeImpl(
    const std::string& input_json,
    const ToolExecutionContext& context) {
    Future<ToolResult> future;

    try {
        // Parse input
        json input = json::parse(input_json);

        if (!input.contains("command") || !input["command"].is_string()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Missing or invalid 'command' parameter";
            future.set(result);
            return future;
        }

        std::string command = input["command"].get<std::string>();
        int timeout_ms = input.contains("timeout") && input["timeout"].is_number_integer()
            ? std::min(input["timeout"].get<int>(), MAX_TIMEOUT_MS)
            : DEFAULT_TIMEOUT_MS;

        LOG_INFO("AgentEngine", "[BashTool] Executing: " << command);

        // Execute command
        std::string stdoutOutput;
        std::string stderrOutput;
        int exit_code = 0;
        bool timed_out = false;
        bool cancelled = false;

        bool success = m_executor->execute(
            command,
            timeout_ms,
            stdoutOutput,
            stderrOutput,
            exit_code,
            timed_out,
            cancelled,
            context.is_cancelled
        );

        // Build output
        BashOutput output;
        output.exit_code = exit_code;
        output.timed_out = timed_out;

        // Truncate outputs
        bool stdoutTruncated = stdoutOutput.size() > MAX_OUTPUT_SIZE;
        bool stderrTruncated = stderrOutput.size() > MAX_OUTPUT_SIZE;
        output.truncated = stdoutTruncated || stderrTruncated;

        output.stdout_result = truncateOutput(stdoutOutput, MAX_OUTPUT_SIZE);
        output.stderr_result = truncateOutput(stderrOutput, MAX_OUTPUT_SIZE);

        // Build result
        ToolResult result;
        result.success =
            success && (exit_code == 0) && !timed_out && !cancelled;

        if (cancelled) {
            result.error_message = "Command cancelled";
        } else if (timed_out) {
            result.error_message = "Command timed out after " + std::to_string(timeout_ms) + "ms";
        } else if (exit_code != 0) {
            std::ostringstream oss;
            oss << "Command exited with code " << exit_code;
            if (!stderrOutput.empty()) {
                oss << ": " << truncateOutput(stderrOutput, 500);
            }
            result.error_message = oss.str();
        }

        result.result = json(output).dump();
        future.set(result);

        if (result.success) {
            LOG_INFO("AgentEngine", "[BashTool] Command completed successfully");
        } else {
            LOG_WARN("AgentEngine", "[BashTool] Command failed: " << result.error_message);
        }

    } catch (const json::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("JSON parse error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[BashTool] JSON error: " << e.what());
    } catch (const std::exception& e) {
        ToolResult result;
        result.success = false;
        result.error_message = std::string("Execution error: ") + e.what();
        future.set(result);
        LOG_ERROR("AgentEngine", "[BashTool] Error: " << e.what());
    }

    return future;
}

// ============================================================================
// Windows Implementation
// ============================================================================

#ifdef _WIN32

#include <windows.h>
#include <cstdio>
#include <io.h>
#include <fcntl.h>
#include <errno.h>

/**
 * @brief Convert string from system code page to UTF-8
 *
 * Windows console output uses the system code page (e.g., CP936/GBK for Chinese).
 * This function converts it to UTF-8 for proper JSON serialization.
 *
 * @param input Input string in system code page encoding
 * @return UTF-8 encoded string
 */
static std::string convertSystemToUtf8(const std::string& input) {
    if (input.empty()) {
        return input;
    }

    // Get the system code page (console output code page)
    UINT cp = GetConsoleOutputCP();
    if (cp == 0) {
        cp = GetACP();  // Fallback to system ANSI code page
    }

    // If already UTF-8 or ASCII, return as-is
    if (cp == 65001 || cp == 20127) {
        return input;
    }

    // First convert from system code page to UTF-16
    int wideLen = MultiByteToWideChar(cp, 0, input.c_str(), -1, nullptr, 0);
    if (wideLen <= 0) {
        // Conversion failed, return original (may contain invalid UTF-8)
        LOG_WARN("AgentEngine", "[BashTool] Failed to convert to UTF-16, error: " << GetLastError());
        return input;
    }

    std::wstring wideStr(wideLen, L'\0');
    MultiByteToWideChar(cp, 0, input.c_str(), -1, &wideStr[0], wideLen);

    // Then convert from UTF-16 to UTF-8
    int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wideStr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (utf8Len <= 0) {
        LOG_WARN("AgentEngine", "[BashTool] Failed to convert to UTF-8, error: " << GetLastError());
        return input;
    }

    std::string utf8Str(utf8Len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wideStr.c_str(), -1, &utf8Str[0], utf8Len, nullptr, nullptr);

    // Remove null terminator
    utf8Str.pop_back();

    return utf8Str;
}

std::string WindowsExecutor::getShellCommand(const std::string& command) {
    return command;
}

bool WindowsExecutor::execute(const std::string& command,
                              int timeout_ms,
                              std::string& stdoutOutput,
                              std::string& stderrOutput,
                              int& exit_code,
                              bool& timed_out,
                              bool& cancelled,
                              std::function<bool()> isCancelled) {
    stdoutOutput.clear();
    stderrOutput.clear();
    exit_code = -1;
    timed_out = false;
    cancelled = false;

    LOG_INFO("AgentEngine", "[BashTool] WindowsExecutor::execute - Starting: " << command);

    // 使用独立线程 + 条件变量模式 (参考 engine/agent/tool_manager.h 的实现)
    // The worker can outlive this function after a timeout/cancellation. Keep
    // every object it touches in shared state rather than capturing stack
    // variables by reference.
    struct SharedState {
        std::mutex mutex;
        std::condition_variable cv;
        std::string output;
        int exitCode = -1;
        bool completed = false;
    };
    auto state = std::make_shared<SharedState>();

    // 在单独的线程中执行命令
    std::thread commandThread([state, command]() {
        // 使用 echo. | 发送空输入，避免交互式命令（如 date/time）阻塞
        // 不使用 cmd /c 避免弹出终端窗口
        std::string fullCommand = "echo. | " + command + " 2>&1";
        LOG_INFO("AgentEngine", "[BashTool] Worker thread calling _popen");

        FILE* pipe = _popen(fullCommand.c_str(), "r");
        if (!pipe) {
            LOG_ERROR("AgentEngine", "[BashTool] _popen failed in worker thread");
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                state->completed = true;
            }
            state->cv.notify_one();
            return;
        }

        LOG_INFO("AgentEngine", "[BashTool] _popen succeeded in worker thread, reading output");

        std::array<char, 128> buffer;
        std::string localOutput;
        while (fgets(buffer.data(), buffer.size(), pipe) != nullptr) {
            localOutput += buffer.data();
        }

        const int localExitCode = _pclose(pipe);

        // Convert from system code page to UTF-8
        localOutput = convertSystemToUtf8(localOutput);

        LOG_INFO("AgentEngine", "[BashTool] Worker thread completed, exit code: " << localExitCode);

        {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->output = std::move(localOutput);
            state->exitCode = localExitCode;
            state->completed = true;
        }
        state->cv.notify_one();
    });

    // 等待命令完成或超时
    std::unique_lock<std::mutex> lock(state->mutex);
    auto timeoutDuration = std::chrono::milliseconds(timeout_ms);

    LOG_INFO("AgentEngine", "[BashTool] Waiting for command completion (timeout: " << timeout_ms << "ms)");

    const auto deadline = std::chrono::steady_clock::now() + timeoutDuration;
    while (!state->completed && std::chrono::steady_clock::now() < deadline &&
           !(isCancelled && isCancelled())) {
        state->cv.wait_for(lock, std::chrono::milliseconds(20));
    }
    if (state->completed) {
        // 命令在超时前完成
        LOG_INFO("AgentEngine", "[BashTool] Command completed in time");
        lock.unlock();
        commandThread.join();

        stdoutOutput = std::move(state->output);
        exit_code = state->exitCode;
        // stderr 已经合并到 stdout (通过 2>&1)

        LOG_INFO("AgentEngine", "[BashTool] Final result - exit code: " << exit_code << ", output size: " << stdoutOutput.size());
        return true;
    } else {
        cancelled = isCancelled && isCancelled();
        // 超时 - 分离线程让其自行结束
        timed_out = !cancelled;
        LOG_WARN("AgentEngine", "[BashTool] Command timed out after " << timeout_ms << "ms, detaching thread");

        lock.unlock();
        commandThread.detach();  // 分离线程，让它自行结束

        stdoutOutput = "[Command timed out]";
        return true;
    }
}

// ============================================================================
// Unix Implementation
// ============================================================================

#else

#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>
#include <fcntl.h>

std::string UnixExecutor::getShellCommand(const std::string& command) {
    return "/bin/sh -c '" + command + "'";
}

bool UnixExecutor::execute(const std::string& command,
                          int timeout_ms,
                          std::string& stdoutOutput,
                          std::string& stderrOutput,
                          int& exit_code,
                          bool& timed_out,
                          bool& cancelled,
                          std::function<bool()> isCancelled) {
    stdoutOutput.clear();
    stderrOutput.clear();
    exit_code = -1;
    timed_out = false;
    cancelled = false;

    // Create pipes
    int stdoutPipe[2] = {-1, -1};
    int stderrPipe[2] = {-1, -1};

    if (pipe(stdoutPipe) < 0 || pipe(stderrPipe) < 0) {
        return false;
    }

    // Fork
    pid_t pid = fork();
    if (pid < 0) {
        close(stdoutPipe[0]);
        close(stdoutPipe[1]);
        close(stderrPipe[0]);
        close(stderrPipe[1]);
        return false;
    }

    if (pid == 0) {
        // Child process
        close(stdoutPipe[0]);
        close(stderrPipe[0]);
        dup2(stdoutPipe[1], STDOUT_FILENO);
        dup2(stderrPipe[1], STDERR_FILENO);
        close(stdoutPipe[1]);
        close(stderrPipe[1]);

        execl("/bin/sh", "sh", "-c", command.c_str(), nullptr);
        _exit(127);  // exec failed
    }

    // Parent process
    close(stdoutPipe[1]);
    close(stderrPipe[1]);

    // Set non-blocking
    fcntl(stdoutPipe[0], F_SETFL, O_NONBLOCK);
    fcntl(stderrPipe[0], F_SETFL, O_NONBLOCK);

    // Read output with timeout
    auto start_time = std::chrono::steady_clock::now();
    char buffer[4096];
    ssize_t bytesRead;

    while (true) {
        // Read stdout
        while ((bytesRead = read(stdoutPipe[0], buffer, sizeof(buffer) - 1)) > 0) {
            buffer[bytesRead] = '\0';
            stdoutOutput += buffer;
        }

        // Read stderr
        while ((bytesRead = read(stderrPipe[0], buffer, sizeof(buffer) - 1)) > 0) {
            buffer[bytesRead] = '\0';
            stderrOutput += buffer;
        }

        // Check if child has exited
        int status;
        pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid) {
            // Child exited
            if (WIFEXITED(status)) {
                exit_code = WEXITSTATUS(status);
            } else if (WIFSIGNALED(status)) {
                exit_code = 128 + WTERMSIG(status);
            }
            break;
        }

        if (isCancelled && isCancelled()) {
            cancelled = true;
            kill(pid, SIGKILL);
            waitpid(pid, nullptr, 0);
            break;
        }

        // Check timeout
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start_time);
        if (elapsed.count() >= timeout_ms) {
            timed_out = true;
            kill(pid, SIGKILL);
            waitpid(pid, nullptr, 0);
            break;
        }

        // Small sleep to avoid busy loop
        usleep(10000);  // 10ms
    }

    // Final read
    while ((bytesRead = read(stdoutPipe[0], buffer, sizeof(buffer) - 1)) > 0) {
        buffer[bytesRead] = '\0';
        stdoutOutput += buffer;
    }
    while ((bytesRead = read(stderrPipe[0], buffer, sizeof(buffer) - 1)) > 0) {
        buffer[bytesRead] = '\0';
        stderrOutput += buffer;
    }

    close(stdoutPipe[0]);
    close(stderrPipe[0]);

    return true;
}

#endif

} // namespace agent_engine
