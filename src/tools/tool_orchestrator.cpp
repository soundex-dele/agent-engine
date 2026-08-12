#include "agent_engine/tools/tool_orchestrator.h"
#include "agent_engine/core/message_types.h"
#include "utils/logger.h"
#include <sstream>
#include <algorithm>
#include <thread>
#include <chrono>

namespace agent_engine {

// ============================================================================
// Constructor
// ============================================================================

ToolOrchestrator::ToolOrchestrator(
    std::shared_ptr<ToolManager> tool_manager,
    const Config& config
)
    : m_toolManager(tool_manager)
    , m_config(config)
{
}

ToolOrchestrator::ToolOrchestrator(std::shared_ptr<ToolManager> tool_manager)
    : ToolOrchestrator(tool_manager, Config{})
{
}

// ============================================================================
// Public Methods
// ============================================================================

bool ToolOrchestrator::execute(
    const std::vector<ToolExecutionRequest>& requests,
    const Callbacks& callbacks
) {
    m_cancelled.store(false);

    if (requests.empty()) {
        LOG_DEBUG("ToolOrchestrator", "No tool requests to execute");
        return true;
    }

    LOG_INFO("ToolOrchestrator", "Executing " << requests.size() << " tool requests");

    auto start_time = std::chrono::steady_clock::now();
    const auto deadline = start_time + m_config.total_timeout;

    try {
        // 分割工具请求为批次
        auto batches = partitionRequests(requests);
        LOG_INFO("ToolOrchestrator", "Partitioned into " << batches.size() << " batches");

        // 逐批次执行
        for (size_t i = 0; i < batches.size(); ++i) {
            // 检查取消状态
            if (m_cancelled.load() ||
                (callbacks.is_cancelled && callbacks.is_cancelled())) {
                emitProgress(callbacks, "Tool execution cancelled", "observation");
                LOG_WARN("ToolOrchestrator", "Tool execution cancelled by user");
                return false;
            }

            // 检查总超时
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start_time
            );
            if (elapsed >= m_config.total_timeout) {
                emitProgress(callbacks, "Tool execution timeout", "error");
                LOG_ERROR("ToolOrchestrator", "Tool execution timeout after " << elapsed.count() << "ms");
                return false;
            }

            const auto& batch = batches[i];
            LOG_INFO("ToolOrchestrator", "Executing batch " << (i + 1) << "/" << batches.size() << " with " << batch.size() << " tools");

            // 检查批次是否可以并发执行
            bool canRunConcurrent = std::all_of(batch.begin(), batch.end(),
                [this](const ToolExecutionRequest& req) {
                    return isConcurrencySafe(req.tool_name);
                });

            bool batchSuccess;
            if (canRunConcurrent && batch.size() > 1) {
                LOG_INFO("ToolOrchestrator", "Batch " << (i + 1) << " will execute concurrently");
                batchSuccess = executeConcurrent(batch, callbacks, deadline);
            } else {
                LOG_INFO("ToolOrchestrator", "Batch " << (i + 1) << " will execute serially");
                batchSuccess = executeSerial(batch, callbacks, deadline);
            }

            if (!batchSuccess) {
                // emitProgress(callbacks, "Tool batch execution failed", "error");
                LOG_ERROR("ToolOrchestrator", "Batch " << (i + 1) << " execution failed");
                return false;
            }

            LOG_INFO("ToolOrchestrator", "Batch " << (i + 1) << " completed successfully");
        }

        auto totalElapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start_time
        );
        LOG_INFO("ToolOrchestrator", "All tool executions completed successfully in " << totalElapsed.count() << "ms");
        return true;

    } catch (const std::exception& e) {
        emitProgress(callbacks, std::string("Tool execution error: ") + e.what(), "error");
        LOG_ERROR("ToolOrchestrator", "Exception during tool execution: " << e.what());
        return false;
    }
}

void ToolOrchestrator::cancel() {
    m_cancelled.store(true);
}

bool ToolOrchestrator::isConcurrencySafe(const std::string& tool_name) const {
    // Following TypeScript pattern: ask the tool itself
    // TS: isConcurrencySafe() { return true/false }
    auto tool = m_toolManager->getTool(tool_name);
    if (tool) {
        return tool->isConcurrencySafe();
    }

    // Fallback for unknown tools: assume not safe
    return false;
}

// ============================================================================
// Private Methods
// ============================================================================

std::vector<std::vector<ToolExecutionRequest>> ToolOrchestrator::partitionRequests(
    const std::vector<ToolExecutionRequest>& requests
) const {
    std::vector<std::vector<ToolExecutionRequest>> batches;

    if (requests.empty()) {
        LOG_DEBUG("ToolOrchestrator", "No requests to partition");
        return batches;
    }

    LOG_DEBUG("ToolOrchestrator", "Partitioning " << requests.size() << " tool requests");

    std::vector<ToolExecutionRequest> currentBatch;
    bool currentIsConcurrentSafe = isConcurrencySafe(requests[0].tool_name);

    for (const auto& req : requests) {
        bool reqIsConcurrentSafe = isConcurrencySafe(req.tool_name);

        if (reqIsConcurrentSafe == currentIsConcurrentSafe) {
            // 同类工具，添加到当前批次
            currentBatch.push_back(req);
        } else {
            // 不同类工具，开始新批次
            if (!currentBatch.empty()) {
                batches.push_back(std::move(currentBatch));
                LOG_DEBUG("ToolOrchestrator", "Created batch with " << batches.back().size() << " tools (concurrent: " << currentIsConcurrentSafe << ")");
            }
            currentBatch = {req};
            currentIsConcurrentSafe = reqIsConcurrentSafe;
        }
    }

    // 添加最后一个批次
    if (!currentBatch.empty()) {
        batches.push_back(std::move(currentBatch));
        LOG_DEBUG("ToolOrchestrator", "Created final batch with " << batches.back().size() << " tools (concurrent: " << currentIsConcurrentSafe << ")");
    }

    return batches;
}

bool ToolOrchestrator::executeSerial(
    const std::vector<ToolExecutionRequest>& requests,
    const Callbacks& callbacks,
    std::chrono::steady_clock::time_point deadline
) {
    LOG_DEBUG("ToolOrchestrator", "Executing " << requests.size() << " tools serially");

    auto cancelled = std::make_shared<std::atomic<bool>>(m_cancelled.load());

    for (size_t i = 0; i < requests.size(); ++i) {
        // 检查取消状态
        if (m_cancelled.load() ||
            (callbacks.is_cancelled && callbacks.is_cancelled())) {
            LOG_WARN("ToolOrchestrator", "Serial execution cancelled at tool " << (i + 1));
            return false;
        }

        LOG_DEBUG("ToolOrchestrator", "Serial execution: tool " << (i + 1) << "/" << requests.size());
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            cancelled->store(true);
            emitProgress(callbacks, "Tool execution timeout", "error");
            return false;
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - now);
        auto result = executeTool(requests[i], callbacks, cancelled,
                                  std::min(m_config.timeout, remaining));

        // 发送工具结果消息
        emitToolResultMessage(callbacks, result);

        // 通知完成
        if (callbacks.on_complete) {
            callbacks.on_complete(result);
        }

        // 如果工具失败，停止执行
        if (result.is_error) {
            LOG_WARN("ToolOrchestrator", "Serial execution failed at tool " << (i + 1) << ": " << result.error_message);
            return false;
        }
    }

    LOG_DEBUG("ToolOrchestrator", "Serial execution completed successfully");
    return true;
}

bool ToolOrchestrator::executeConcurrent(
    const std::vector<ToolExecutionRequest>& requests,
    const Callbacks& callbacks,
    std::chrono::steady_clock::time_point deadline
) {
    LOG_DEBUG("ToolOrchestrator", "Executing " << requests.size() << " tools concurrently");

    auto cancelled = std::make_shared<std::atomic<bool>>(false);
    bool allSuccess = true;
    const std::size_t limit = m_config.max_concurrent > 0
        ? static_cast<std::size_t>(m_config.max_concurrent) : 1u;
    std::vector<std::future<ToolExecutionResult>> futures;
    futures.reserve(std::min(limit, requests.size()));

    // 启动所有工具
    for (const auto& req : requests) {
        if (futures.size() == limit) {
            const auto now = std::chrono::steady_clock::now();
            auto ready = std::find_if(futures.begin(), futures.end(), [](auto& f) {
                return f.wait_for(std::chrono::milliseconds(0)) ==
                       std::future_status::ready;
            });
            while (ready == futures.end() &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                ready = std::find_if(futures.begin(), futures.end(), [](auto& f) {
                    return f.wait_for(std::chrono::milliseconds(0)) ==
                           std::future_status::ready;
                });
            }
            if (now >= deadline || ready == futures.end()) {
                cancelled->store(true);
                allSuccess = false;
                break;
            }
            auto result = ready->get();
            futures.erase(ready);
            emitToolResultMessage(callbacks, result);
            if (callbacks.on_complete) callbacks.on_complete(result);
            if (result.is_error) allSuccess = false;
        }
        futures.push_back(std::async(std::launch::async,
            [this, req, callbacks, cancelled, deadline]() -> ToolExecutionResult {
                const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                    deadline - std::chrono::steady_clock::now());
                return executeTool(req, callbacks, cancelled,
                                   std::min(m_config.timeout, remaining));
            }
        ));
    }

    LOG_DEBUG("ToolOrchestrator", "Started " << futures.size() << " concurrent tool executions");

    // 等待所有工具完成
    for (size_t i = 0; i < futures.size(); ++i) {
        auto ready = std::find_if(
            futures.begin() + static_cast<std::ptrdiff_t>(i), futures.end(),
            [](auto& f) {
                return f.wait_for(std::chrono::milliseconds(0)) ==
                       std::future_status::ready;
            });
        while (ready == futures.end() &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            ready = std::find_if(
                futures.begin() + static_cast<std::ptrdiff_t>(i), futures.end(),
                [](auto& f) {
                    return f.wait_for(std::chrono::milliseconds(0)) ==
                           std::future_status::ready;
                });
        }
        if (ready == futures.end()) {
            emitProgress(callbacks, "Tool execution timeout", "error");
            cancelled->store(true);
            allSuccess = false;
            break;
        }
        if (ready != futures.end()) {
            std::iter_swap(futures.begin() + static_cast<std::ptrdiff_t>(i), ready);
        }
        // 检查超时
        if (futures[i].wait_for(m_config.timeout) != std::future_status::ready) {
            emitProgress(callbacks, "Tool execution timeout", "error");
            cancelled->store(true);
            allSuccess = false;
            LOG_ERROR("ToolOrchestrator", "Concurrent execution timeout at tool " << (i + 1));
            break;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            cancelled->store(true);
            allSuccess = false;
            break;
        }
        auto result = futures[i].get();
        // 发送工具结果消息
        emitToolResultMessage(callbacks, result);

        // 通知完成
        if (callbacks.on_complete) {
            callbacks.on_complete(result);
        }

        if (result.is_error) {
            allSuccess = false;
            LOG_WARN("ToolOrchestrator", "Tool " << (i + 1) << " in concurrent batch failed: " << result.error_message);
        }
    }

    if (allSuccess) {
        LOG_DEBUG("ToolOrchestrator", "All concurrent tools completed successfully");
    } else {
        LOG_WARN("ToolOrchestrator", "Concurrent execution completed with some failures");
    }

    return allSuccess;
}

ToolExecutionResult ToolOrchestrator::executeTool(
    const ToolExecutionRequest& request,
    const Callbacks& callbacks,
    std::shared_ptr<std::atomic<bool>> cancelled,
    std::chrono::milliseconds timeout
) {
    ToolExecutionResult result;
    result.tool_use_id = request.tool_use_id;
    result.tool_name = request.tool_name;
    result.is_error = false;
    ToolExecutionContext executionContext = request.context;
    const auto originalCancellation = executionContext.is_cancelled;
    executionContext.is_cancelled =
        [this, cancelled, originalCancellation, callbacks]() {
            return m_cancelled.load() || cancelled->load() ||
                   (originalCancellation && originalCancellation()) ||
                   (callbacks.is_cancelled && callbacks.is_cancelled());
        };

    LOG_INFO("ToolOrchestrator", "Executing tool '" << request.tool_name << "' (id: " << request.tool_use_id << ")");

    try {
        // 检查取消状态
        if (m_cancelled.load() || cancelled->load() ||
            (callbacks.is_cancelled && callbacks.is_cancelled())) {
            result.is_error = true;
            result.error_message = "Tool execution cancelled";
            LOG_WARN("ToolOrchestrator", "Tool '" << request.tool_name << "' execution cancelled");
            return result;
        }

        LOG_DEBUG("ToolOrchestrator", "Tool input: " << request.tool_input);

        if (callbacks.on_start) {
            callbacks.on_start(request);
        }

        // 发送工具使用消息
        emitToolUseMessage(callbacks, request);

        // 检查权限 - Following TypeScript pattern
        // First, check tool's own permission check
        auto tool = m_toolManager->getTool(request.tool_name);
        if (tool) {
            LOG_DEBUG("ToolOrchestrator", "Tool '" << request.tool_name << "' found, checking permissions");
            auto permCheck = tool->checkPermissions(request.tool_input);

            if (permCheck.requiresAsk()) {
                // Tool asks for permission - use callback
                LOG_INFO("ToolOrchestrator", "Tool '" << request.tool_name << "' requires permission: " << permCheck.message);
                if (callbacks.on_permission) {
                    auto decision = callbacks.on_permission(request.tool_name, permCheck.updated_input.empty() ? request.tool_input : permCheck.updated_input);
                    if (!decision.isAllowed()) {
                        result.is_error = true;
                        result.error_message = decision.reason.empty() ? permCheck.message : decision.reason;
                        LOG_WARN("ToolOrchestrator", "Tool '" << request.tool_name << "' permission denied: " << result.error_message);
                        return result;
                    }
                    LOG_INFO("ToolOrchestrator", "Tool '" << request.tool_name << "' permission granted");
                    executionContext.permission_granted = true;
                } else {
                    // No callback but tool requires ask - fail
                    result.is_error = true;
                    result.error_message = permCheck.message;
                    LOG_ERROR("ToolOrchestrator", "Tool '" << request.tool_name << "' requires permission but no callback provided");
                    return result;
                }
            } else if (permCheck.isDenied()) {
                // Tool denies execution outright
                result.is_error = true;
                result.error_message = permCheck.message;
                LOG_ERROR("ToolOrchestrator", "Tool '" << request.tool_name << "' denied execution: " << permCheck.message);
                return result;
            }
            LOG_DEBUG("ToolOrchestrator", "Tool '" << request.tool_name << "' permission check passed");
            // If ALLOW, continue to execution
        } else {
            // Tool not found, but still check legacy permission callback
            LOG_WARN("ToolOrchestrator", "Tool '" << request.tool_name << "' not found in tool manager");
            if (callbacks.on_permission) {
                auto decision = callbacks.on_permission(request.tool_name, request.tool_input);
                if (!decision.isAllowed()) {
                    result.is_error = true;
                    result.error_message = decision.reason.empty() ? "Permission denied" : decision.reason;
                    LOG_WARN("ToolOrchestrator", "Tool '" << request.tool_name << "' permission denied: " << result.error_message);
                    return result;
                }
            }
        }

        LOG_INFO("ToolOrchestrator", "Starting tool execution: " << request.tool_name);

        // 执行工具
        auto future = m_toolManager->execute(
            request.tool_name,
            request.tool_input,
            executionContext
        );

        // 等待结果
        auto toolResult = future.get(timeout);

        if (m_cancelled.load() || cancelled->load() ||
            (callbacks.is_cancelled && callbacks.is_cancelled())) {
            result.is_error = true;
            result.error_message = "Tool execution cancelled";
        } else if (toolResult.success) {
            result.result = toolResult.result;
            LOG_INFO("ToolOrchestrator", "Tool '" << request.tool_name << "' executed successfully");
        } else {
            result.is_error = true;
            result.error_message = toolResult.error_message;
            result.result = toolResult.error_message;
            LOG_ERROR("ToolOrchestrator", "Tool '" << request.tool_name << "' execution failed: " << toolResult.error_message);
        }

    } catch (const std::exception& e) {
        result.is_error = true;
        result.error_message = e.what();
        LOG_ERROR("ToolOrchestrator", "Exception executing tool '" << request.tool_name << "': " << e.what());
    }

    return result;
}

void ToolOrchestrator::emitToolUseMessage(
    const Callbacks& callbacks,
    const ToolExecutionRequest& request
) {
    if (!callbacks.on_progress) {
        return;
    }

    auto msg = SDKToolUseMessage::create(
        request.tool_use_id,
        request.tool_name,
        request.tool_input,
        "executing"
    );

    callbacks.on_progress(msg);
}

void ToolOrchestrator::emitToolResultMessage(
    const Callbacks& callbacks,
    const ToolExecutionResult& result
) {
    if (!callbacks.on_progress) {
        return;
    }

    auto msg = SDKToolResultMessage::create(
        result.tool_use_id,
        result.tool_name,
        result.is_error ? result.error_message : result.result,
        result.is_error,
        result.error_message
    );

    callbacks.on_progress(msg);
}

void ToolOrchestrator::emitProgress(
    const Callbacks& callbacks,
    const std::string& content,
    const std::string& step_type
) {
    if (!callbacks.on_progress) {
        return;
    }

    auto msg = SDKProgressMessage::create(content, step_type);
    callbacks.on_progress(msg);
}

} // namespace agent_engine
