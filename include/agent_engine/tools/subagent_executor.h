#ifndef AGENT_ENGINE_TOOLS_SUBAGENT_EXECUTOR_H
#define AGENT_ENGINE_TOOLS_SUBAGENT_EXECUTOR_H

#include <chrono>
#include <memory>
#include <string>

namespace agent_engine {

/**
 * @brief Request to launch a subagent.
 *
 * Minimal Claw-owned description of a subagent invocation. The executor is
 * responsible for mapping these fields onto whatever concrete agent runtime
 * it fronts (e.g. CallbackQueryEngine today, a future native executor).
 */
struct SubagentRequest {
    std::string agentType;
    std::string description;
    std::string prompt;
    std::string model;
    std::string sessionId;
    std::string chainId;
    std::string parentToolCallId;
    int depth = 0;
    std::chrono::milliseconds timeout{300000};
};

/**
 * @brief Result of a subagent execution.
 */
struct SubagentResult {
    bool success = false;
    std::string content;
    std::string error;
};

/**
 * @brief Handle to an in-flight subagent execution.
 *
 * Returned by ISubagentExecutor::start(). The caller drives completion via
 * wait() and may cancel via cancel(). Implementations must be safe to destroy
 * even if wait() was never called.
 */
class ISubagentExecution {
public:
    virtual ~ISubagentExecution() = default;

    /**
     * @brief Block until the subagent completes or the timeout elapses.
     * @param timeout Maximum time to wait.
     * @return The subagent result (success=false on timeout/error).
     */
    virtual SubagentResult wait(std::chrono::milliseconds timeout) = 0;

    /**
     * @brief Request cancellation of the in-flight subagent. Best-effort,
     *        non-throwing. A subsequent wait() should return promptly with a
     *        failure result.
     */
    virtual void cancel() noexcept = 0;
};

/**
 * @brief Abstract interface for launching subagents.
 *
 * AgentTool depends only on this interface, decoupling it from any specific
 * agent runtime (CallbackQueryEngine, etc.). Production code binds a concrete
 * implementation via AgentTool::setSubagentExecutor().
 */
class ISubagentExecutor {
public:
    virtual ~ISubagentExecutor() = default;

    /**
     * @brief Start a subagent for the given request.
     * @param request Description of the subagent to launch.
     * @return A handle to the in-flight execution, or nullptr if the
     *         executor could not start the subagent.
     */
    virtual std::shared_ptr<ISubagentExecution> start(const SubagentRequest& request) = 0;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_SUBAGENT_EXECUTOR_H
