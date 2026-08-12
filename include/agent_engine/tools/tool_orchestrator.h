#ifndef AGENT_ENGINE_TOOLS_TOOL_ORCHESTRATOR_H
#define AGENT_ENGINE_TOOLS_TOOL_ORCHESTRATOR_H

#include "agent_engine/core/types.h"
#include "tool_manager.h"
#include <functional>
#include <memory>
#include <vector>
#include <future>
#include <atomic>
#include <mutex>
#include <chrono>

namespace agent_engine {

/**
 * @brief 工具执行进度回调
 */
using ToolProgressCallback = std::function<void(const SDKMessage&)>;

/**
 * @brief 工具执行请求
 */
struct ToolExecutionRequest {
    std::string tool_use_id;       // Tool use ID from LLM
    std::string tool_name;
    std::string tool_input;        // JSON string
    std::string query_id;          // Query ID for context
    ToolExecutionContext context;

    ToolExecutionRequest() = default;
    ToolExecutionRequest(const std::string& id, const std::string& name,
                        const std::string& input, const std::string& qid,
                        ToolExecutionContext executionContext = {})
        : tool_use_id(id), tool_name(name), tool_input(input), query_id(qid),
          context(std::move(executionContext)) {}
};

/**
 * @brief 工具执行结果
 */
struct ToolExecutionResult {
    std::string tool_use_id;
    std::string tool_name;
    std::string result;
    bool is_error;
    std::string error_message;

    ToolExecutionResult() : is_error(false) {}
};

/**
 * @brief 工具编排器
 *
 * 功能：
 * - 并发安全工具并行执行
 * - 非并发安全工具串行执行
 * - 工具执行状态跟踪
 * - 超时控制
 * - 进度消息产出
 *
 * 设计原则：
 * - 遵循 Claude Code 的 StreamingToolExecutor 模式
 * - 并发安全工具可以并行执行（如 Glob, Grep）
 * - 非并发安全工具必须串行执行（如 Bash, Edit）
 */
class ToolOrchestrator {
public:
    /**
     * @brief 配置
     */
    struct Config {
        int max_concurrent = 10;                       // 最大并发工具数
        std::chrono::milliseconds timeout{120000};     // 单个工具超时
        std::chrono::milliseconds total_timeout{300000}; // 总执行超时
        bool enable_progress = true;                   // 是否启用进度消息
    };

    /**
     * @brief 工具执行回调
     */
    struct Callbacks {
        std::function<void(const ToolExecutionRequest&)> on_start;
        ToolProgressCallback on_progress;              // 进度回调
        std::function<void(const ToolExecutionResult&)> on_complete;  // 完成回调
        std::function<ToolUseDecision(const std::string&, const std::string&)> on_permission;  // 权限检查
        std::function<bool()> is_cancelled;
    };

    ToolOrchestrator(
        std::shared_ptr<ToolManager> tool_manager,
        const Config& config
    );

    // Convenience constructor with default config
    ToolOrchestrator(std::shared_ptr<ToolManager> tool_manager);

    ~ToolOrchestrator() = default;

    /**
     * @brief 执行工具调用批次
     *
     * @param requests 工具执行请求列表
     * @param callbacks 回调集合
     * @return true 如果所有工具执行成功，false 如果有工具失败
     */
    bool execute(
        const std::vector<ToolExecutionRequest>& requests,
        const Callbacks& callbacks
    );

    /**
     * @brief 取消正在执行的工具
     */
    void cancel();

    /**
     * @brief 检查工具是否并发安全
     *
     * 并发安全工具：
     * - 只读操作（Glob, Grep, Read）
     * - 独立状态操作
     *
     * 非并发安全工具：
     * - 写入操作（Edit, Write）
     * - 状态依赖操作（Bash）
     */
    bool isConcurrencySafe(const std::string& tool_name) const;

private:
    /**
     * @brief 分割工具调用为批次
     *
     * 返回：[并发批次1, 串行批次1, 并发批次2, ...]
     * 同一批次内的工具可以并行执行
     */
    std::vector<std::vector<ToolExecutionRequest>> partitionRequests(
        const std::vector<ToolExecutionRequest>& requests
    ) const;

    /**
     * @brief 执行工具批次 (串行)
     */
    bool executeSerial(
        const std::vector<ToolExecutionRequest>& requests,
        const Callbacks& callbacks,
        std::chrono::steady_clock::time_point deadline
    );

    /**
     * @brief 执行工具批次 (并发)
     */
    bool executeConcurrent(
        const std::vector<ToolExecutionRequest>& requests,
        const Callbacks& callbacks,
        std::chrono::steady_clock::time_point deadline
    );

    /**
     * @brief 执行单个工具
     */
    ToolExecutionResult executeTool(
        const ToolExecutionRequest& request,
        const Callbacks& callbacks,
        std::shared_ptr<std::atomic<bool>> cancelled,
        std::chrono::milliseconds timeout
    );

    /**
     * @brief 发送工具使用消息
     */
    void emitToolUseMessage(
        const Callbacks& callbacks,
        const ToolExecutionRequest& request
    );

    /**
     * @brief 发送工具结果消息
     */
    void emitToolResultMessage(
        const Callbacks& callbacks,
        const ToolExecutionResult& result
    );

    /**
     * @brief 发送进度消息
     */
    void emitProgress(
        const Callbacks& callbacks,
        const std::string& content,
        const std::string& step_type = ""
    );

    std::shared_ptr<ToolManager> m_toolManager;
    Config m_config;
    std::atomic<bool> m_cancelled{false};
    mutable std::mutex m_mutex;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_TOOL_ORCHESTRATOR_H
