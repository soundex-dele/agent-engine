#ifndef AGENT_ENGINE_TOOLS_TOOL_MANAGER_H
#define AGENT_ENGINE_TOOLS_TOOL_MANAGER_H

#include "agent_engine/core/types.h"
#include "permission_manager.h"
#include <string>
#include <unordered_map>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>
#include <cstdint>

namespace agent_engine {

struct ToolExecutionContext {
    std::uint64_t request_id = 0;
    std::function<bool()> is_cancelled;
    // Set only after the workflow/orchestrator has resolved a PROMPT_USER
    // decision. Direct ToolManager callers default to unapproved.
    bool permission_granted = false;

    bool isCancellationRequested() const {
        return is_cancelled && is_cancelled();
    }
};

/**
 * @brief Permission check result
 * Following TypeScript CanUseToolFn return pattern
 */
struct PermissionCheckResult {
    enum class Behavior {
        ALLOW,      // Tool can execute without user interaction
        ASK,        // Ask user for permission/confirmation
        DENY        // Tool is denied
    };

    Behavior behavior;
    std::string message;           // Message to show user (e.g., "Answer questions?")
    std::string updated_input;     // Modified input (if any)

    static PermissionCheckResult allow() {
        return {Behavior::ALLOW, "", ""};
    }

    static PermissionCheckResult ask(const std::string& msg, const std::string& input = "") {
        return {Behavior::ASK, msg, input};
    }

    static PermissionCheckResult deny(const std::string& msg = "Permission denied") {
        return {Behavior::DENY, msg, ""};
    }

    bool isAllowed() const { return behavior == Behavior::ALLOW; }
    bool requiresAsk() const { return behavior == Behavior::ASK; }
    bool isDenied() const { return behavior == Behavior::DENY; }
};

/**
 * @brief Base Tool class following TypeScript Tool interface pattern
 *
 * Tools self-describe their behavior through virtual methods:
 * - requiresUserInteraction(): Does this tool need direct user input?
 * - checkPermissions(): What permission check is needed?
 * - shouldDefer(): Should execution be deferred?
 * - isEnabled(): Is this tool available in current context?
 */
class Tool {
public:
    struct Info {
        std::string name;
        std::string description;
        std::string input_schema;  // JSON schema string
        PermissionLevel required_permission;
        bool requires_user_confirmation;
    };

    virtual ~Tool() = default;

    // ========================================================================
    // Core Methods (required)
    // ========================================================================

    virtual Info getInfo() const = 0;
    virtual Future<ToolResult> execute(const std::string& input_json) = 0;
    virtual Future<ToolResult> executeWithContext(
        const std::string& input_json,
        const ToolExecutionContext& context) {
        if (context.isCancellationRequested()) {
            Future<ToolResult> future;
            ToolResult result;
            result.success = false;
            result.error_message = "Tool execution cancelled";
            future.set(result);
            return future;
        }
        auto future = execute(input_json);
        auto result = future.get();
        if (context.isCancellationRequested()) {
            result.success = false;
            result.result.clear();
            result.error_message = "Tool execution cancelled";
        }
        Future<ToolResult> checked;
        checked.set(result);
        return checked;
    }

    // ========================================================================
    // Self-Describing Properties (following TypeScript pattern)
    // ========================================================================

    /**
     * @brief Does this tool require direct user interaction?
     * Following TypeScript requiresUserInteraction() pattern.
     * Tools that return true will block until user responds.
     *
     * Examples: AskUserQuestion, interactive prompts
     *
     * @return true if tool needs user input, false otherwise
     */
    virtual bool requiresUserInteraction() const {
        return false;
    }

    /**
     * @brief Check what permission is needed for this tool execution
     * Following TypeScript checkPermissions() pattern.
     *
     * Return values:
     * - Behavior::ALLOW - Tool can execute immediately
     * - Behavior::ASK - Ask user for confirmation (with message)
     * - Behavior::DENY - Tool is denied
     *
     * @param input_json The tool input (may be modified in updated_input)
     * @return PermissionCheckResult with behavior and optional message
     */
    virtual PermissionCheckResult checkPermissions(const std::string& input_json) const {
        // Default: allow all executions (override for permission-aware tools)
        (void)input_json;  // Suppress unused warning
        return PermissionCheckResult::allow();
    }

    /**
     * @brief Should this tool's execution be deferred?
     * Following TypeScript shouldDefer pattern.
     * Deferred tools may complete asynchronously.
     *
     * @return true if tool should defer execution, false otherwise
     */
    virtual bool shouldDefer() const {
        return false;
    }

    /**
     * @brief Is this tool enabled in the current context?
     * Following TypeScript isEnabled() pattern.
     * Tools can disable themselves based on environment (e.g., channels active).
     *
     * @return true if tool is available, false otherwise
     */
    virtual bool isEnabled() const {
        return true;
    }

    /**
     * @brief Is this tool safe to run concurrently with other tools?
     * Following TypeScript isConcurrencySafe() pattern.
     *
     * @return true if tool is concurrency-safe, false otherwise
     */
    virtual bool isConcurrencySafe() const {
        return false;  // Default: not safe (requires serialization)
    }

    /**
     * @brief Is this tool read-only (no side effects)?
     * Following TypeScript isReadOnly() pattern.
     *
     * @return true if tool is read-only, false otherwise
     */
    virtual bool isReadOnly() const {
        return false;
    }
};

using ToolCreateFunc = std::function<std::unique_ptr<Tool>()>;

class ToolManager {
public:
    ToolManager(std::shared_ptr<PermissionManager> permissionMgr);
    ~ToolManager() = default;

    // Register tool factory
    void registerTool(const std::string& name, ToolCreateFunc factory,
                      std::optional<PermissionLevel> override_permission = std::nullopt);

    // Register tool instance
    void registerTool(const std::string& name, std::unique_ptr<Tool> tool,
                      std::optional<PermissionLevel> override_permission = std::nullopt);

    // Execute tool
    Future<ToolResult> execute(const std::string& name,
                              const std::string& input_json);
    Future<ToolResult> execute(const std::string& name,
                              const std::string& input_json,
                              const ToolExecutionContext& context);

    // Get tool info
    Tool::Info getToolInfo(const std::string& name) const;

    // List all tools
    std::vector<Tool::Info> listTools() const;

    // Build claw ToolDefinitions from the registered tools. Tool::Info::
    // input_schema is a JSON-schema string; ToolDefinition::input_schema is a
    // parsed nlohmann::json, so parse best-effort (empty object on failure).
    std::vector<ToolDefinition> toDefinitions() const;

    // Check if tool exists
    bool hasTool(const std::string& name) const;

    // Get tool instance for accessing tool properties (following TypeScript pattern)
    std::shared_ptr<Tool> getTool(const std::string& name) const;

private:
    std::shared_ptr<PermissionManager> m_permissionMgr;
    std::unordered_map<std::string, std::shared_ptr<Tool>> m_tools;
    mutable std::mutex m_mutex;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_TOOL_MANAGER_H
