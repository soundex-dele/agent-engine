#include "agent_engine/runtime/engine_subagent_executor.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <variant>

#include "agent_engine/agent_engine.h"  // AgentEngine
#include "agent_engine/runtime/agent_events.h"  // AgentEngineEvent, RequestCompleted, RequestFailed, UserRequest
#include "agent_engine/runtime/workflow_api_types.h"  // SubmitStatus

namespace agent_engine {

namespace {

// ============================================================================
// PreFailedExecution
// ============================================================================
//
// An ISubagentExecution for the failure paths that occur BEFORE a child is
// created (depth exceeded, manager destroyed/stopped, createAgent threw).
// There is no child to tear down, so wait() just returns the precomputed
// failure result immediately and cancel() is a no-op.
class PreFailedExecution : public agent_engine::ISubagentExecution {
public:
    explicit PreFailedExecution(std::string error) : m_result() {
        m_result.success = false;
        m_result.error = std::move(error);
    }

    agent_engine::SubagentResult wait(std::chrono::milliseconds /*timeout*/) override {
        return m_result;
    }

    void cancel() noexcept override {}

private:
    agent_engine::SubagentResult m_result;
};

std::shared_ptr<agent_engine::ISubagentExecution> makePreFailed(
    const std::string& error) {
    return std::make_shared<PreFailedExecution>(error);
}

// ============================================================================
// ManagerChildExecution
// ============================================================================
//
// The ISubagentExecution handle returned by EngineSubagentExecutor::start()
// when a child was actually created. It owns the child AgentId + the manager
// subscription that observes the child's terminal AgentEvent. wait()
// blocks on a condition variable until the terminal event arrives (or the
// timeout elapses), then returns the mapped claw SubagentResult. cancel()
// asks the manager to cancel the child's active turn; the child's resulting
// RequestFailed or RequestCancelled terminal event completes wait() exactly
// once.
//
// Exactly-once cleanup — ALWAYS off the child's worker
// -----------------------------------------------------
//   The child MUST be unsubscribed + destroyed exactly ONCE, and NEVER on the
//   child's own worker thread. The child's terminal AgentEvent is delivered to
//   onAgentEngineEvent synchronously ON the child worker (the manager forwarder
//   runs in-band on whatever thread published it, which for a child turn is the
//   child's SerialExecutor worker). Destroying the child's AgentWorkflow there
//   would destruct a still-joinable SerialExecutor worker (we are on it) =>
//   std::terminate. So finishOnce() — which IS reachable from the child worker
//   via onAgentEngineEvent — only sets the terminal result + notifies the cv; it
//   does NOT clean up. Cleanup is owned by the CONSUMER thread: wait() destroys
//   the child on the parent (caller) worker after the terminal event arrives,
//   and ~ManagerChildExecution() (cleanupOnce) covers the timeout / no-wait /
//   destruction paths. The `m_cleaned` flag taken under the mutex makes cleanup
//   idempotent; because the child worker never touches m_cleaned, there is no
//   race for it between the child and consumer threads.
class ManagerChildExecution : public agent_engine::ISubagentExecution {
public:
    ManagerChildExecution(std::weak_ptr<AgentEngine::ControlBlock> control,
                          AgentId childId)
        : m_control(std::move(control)),
          m_childId(std::move(childId)) {}

    ~ManagerChildExecution() noexcept override {
        try {
            cleanupOnce();
        } catch (...) {
            // Destructor must not throw.
        }
    }

    // Attach the manager subscription AFTER subscribing so the handler can
    // fire only once the subscription object exists on this execution. The
    // handler captures a weak_ptr to this object, so it is a no-op if this
    // object is already gone.
    void setSubscription(AgentEngineSubscription sub) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_subscription = std::move(sub);
    }

    // Terminal failure for the post-creation failure paths (e.g. the manager
    // rejected the child submit). Sets the terminal result so wait() /
    // destruction destroys the child on the consumer thread.
    void markFailed(std::string error) {
        finishOnce(/*success=*/false, /*content=*/"", std::move(error));
    }

    agent_engine::SubagentResult wait(std::chrono::milliseconds timeout) override {
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            if (!m_done) {
                m_cv.wait_for(lock, timeout, [this] { return m_done; });
            }
            if (!m_done) {
                // Timed out. Map to a failure result; cleanup runs on
                // destruction (or cancel) so we do NOT destroy the child here
                // — the child turn may still be running. Return the timeout
                // result; the caller may then call cancel() or let the handle
                // destroy (which cancels + destroys).
                return makeFailure("subagent timeout");
            }
        }
        // Terminal event arrived. Destroy the child HERE, on the consumer
        // (parent) worker thread — never on the child's own worker (see class
        // comment). cleanupOnce is a no-op if destruction already ran; it
        // preserves m_result when m_done is already set, so the result read
        // below sees the terminal content/error.
        cleanupOnce();
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_result;
    }

    void cancel() noexcept override {
        // Ask the manager to cancel the child's active turn. The child's
        // resulting RequestCancelled terminal event sets m_done + m_result and
        // notifies m_cv; wait()/destruction performs cleanup on the consumer
        // thread. If the control block is gone or the child already finished,
        // this is a no-op.
        try {
            auto cb = m_control.lock();
            if (cb && !cb->stopped.load(std::memory_order_acquire)) {
                cb->manager->cancel(m_childId);
            }
        } catch (...) {
            // cancel() is noexcept; swallow.
        }
    }

    // Invoked from the manager event forwarder (on the child's worker thread)
    // when a AgentEngineEvent for this child arrives.
    void onAgentEngineEvent(const AgentEngineEvent& ev) {
        if (ev.agentId != m_childId) {
            return;  // not ours
        }
        if (std::holds_alternative<RequestCompleted>(ev.event)) {
            const auto& completed = std::get<RequestCompleted>(ev.event);
            finishOnce(/*success=*/true, completed.content, /*error=*/"");
        } else if (std::holds_alternative<RequestFailed>(ev.event)) {
            const auto& failed = std::get<RequestFailed>(ev.event);
            finishOnce(/*success=*/false, /*content=*/"",
                       failed.error.message);
        } else if (std::holds_alternative<RequestCancelled>(ev.event)) {
            const auto& cancelled = std::get<RequestCancelled>(ev.event);
            finishOnce(
                /*success=*/false, /*content=*/"",
                cancelled.reason == ErrorCode::Stopped
                    ? "subagent stopped"
                    : "subagent cancelled");
        }
        // RequestStarted / UserQuestionAsked / RequestProgress: ignored (the
        // terminal RequestCompleted/RequestFailed will arrive later).
    }

private:
    // Sets the terminal result + notifies wait(). Does NOT clean up: see the
    // class comment. This method is reachable from the child's own worker (via
    // onAgentEngineEvent), and destroying the child there would tear down a
    // still-joinable SerialExecutor worker => std::terminate. wait() /
    // destruction perform cleanup on the consumer thread. m_done makes the
    // terminal result a single-writer slot (the first terminal event wins; a
    // later one / a timeout-raced event observes m_done and returns).
    void finishOnce(bool success, std::string content, std::string error) {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_done) {
                return;  // already terminal (e.g. timeout raced the event)
            }
            m_result.success = success;
            m_result.content = std::move(content);
            m_result.error = std::move(error);
            m_done = true;
        }
        m_cv.notify_all();
    }

    // Idempotent cleanup used by destruction path. Returns whether THIS call
    // performed the cleanup.
    void cleanupOnce() {
        bool shouldCleanup = false;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_cleaned) {
                return;
            }
            // Mark done so wait() (if still blocked) wakes with a failure and
            // a concurrent terminal event does not try to write m_result.
            if (!m_done) {
                m_result = makeFailure("subagent cancelled");
                m_done = true;
            }
            m_cleaned = true;
            shouldCleanup = true;
        }
        m_cv.notify_all();
        if (shouldCleanup) {
            doCleanup();
        }
    }

    // Performs the actual unsubscribe + child destroy. MUST be called at most
    // once per handle, and NEVER on the child's own worker thread (it would
    // destroy the AgentWorkflow whose SerialExecutor worker is currently
    // executing us => std::terminate). Invoked only from cleanupOnce(), which
    // is reached from wait() / ~ManagerChildExecution() on the consumer thread.
    void doCleanup() {
        // 1. Unsubscribe first so no further manager event is delivered to
        //    this handle while we destroy the child.
        try {
            AgentEngineSubscription sub;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                sub = std::move(m_subscription);
            }
            if (sub.unsubscribe) {
                sub.unsubscribe();
            }
        } catch (...) {
            // Swallow: cleanup must not throw.
        }
        // 2. Destroy the child via the manager. destroyAgent cancels the active
        //    turn + stops the workflow. If the control block is gone (manager
        //    destroyed), the child is already being torn down — skip.
        try {
            auto cb = m_control.lock();
            if (cb && !cb->stopped.load(std::memory_order_acquire)) {
                EngineSubagentExecutor::destroyChild(cb, m_childId);
            }
        } catch (...) {
            // Swallow: cleanup must not throw.
        }
    }

    static agent_engine::SubagentResult makeFailure(const std::string& error) {
        agent_engine::SubagentResult r;
        r.success = false;
        r.error = error;
        return r;
    }

    std::weak_ptr<AgentEngine::ControlBlock> m_control;
    AgentId m_childId;
    AgentEngineSubscription m_subscription;

    std::mutex m_mutex;
    std::condition_variable m_cv;
    bool m_done = false;
    bool m_cleaned = false;
    agent_engine::SubagentResult m_result;
};

}  // namespace

// ============================================================================
// EngineSubagentExecutor
// ============================================================================

EngineSubagentExecutor::EngineSubagentExecutor(
    std::shared_ptr<AgentEngine::ControlBlock> control,
    AgentId parentAgentId,
    AgentConfig childConfigTemplate,
    int maxDepth)
    : m_control(control),
      m_parentAgentId(std::move(parentAgentId)),
      m_childConfigTemplate(std::move(childConfigTemplate)),
      m_maxDepth(maxDepth) {}

AgentId EngineSubagentExecutor::createChild(
    const std::shared_ptr<AgentEngine::ControlBlock>& control,
    const AgentConfig& config,
    const AgentId& parentAgentId) {
    return control->manager->createAgent_(config, parentAgentId);
}

DestroyResult EngineSubagentExecutor::destroyChild(
    const std::shared_ptr<AgentEngine::ControlBlock>& control,
    const AgentId& childAgentId) {
    return control->manager->destroyAgent_(
        childAgentId, AgentDestroyReason::ParentCompleted);
}

std::shared_ptr<agent_engine::ISubagentExecution>
EngineSubagentExecutor::start(const agent_engine::SubagentRequest& request) {
    // 1. Lock the control block. Expired => manager destroyed. Stopped =>
    //    manager stopped. Both yield a failure without touching the manager.
    auto cb = m_control.lock();
    if (!cb) {
        return makePreFailed("manager destroyed");
    }
    if (cb->stopped.load(std::memory_order_acquire)) {
        return makePreFailed("manager stopped");
    }

    // 2. Depth enforcement. The authoritative depth is the parent agent's
    //    own depth (read from the manager — never trusted from model-supplied
    //    JSON carried in the request). A child would run at parentDepth + 1;
    //    reject when that meets/exceeds the configured maxAgentDepth.
    const int parentDepth = cb->manager->depthOf_(m_parentAgentId);
    if (parentDepth + 1 >= m_maxDepth) {
        return makePreFailed("max agent depth exceeded");
    }

    // 3. Derive the child config: clone the template, override the model when
    //    the request specifies one. The child's system instruction stays from
    //    the template (Task 12 wires production defaults); the child runs the
    //    request.prompt.
    AgentConfig childConfig = m_childConfigTemplate;
    if (!request.model.empty()) {
        childConfig.model = request.model;
        childConfig.llm.model = request.model;
    }

    // 4. Create the child agent via the manager. Throws AgentWorkflowException
    //    on configuration/initialization failure — surface as a failed
    //    execution.
    AgentId childId;
    try {
        childId = createChild(cb, childConfig, m_parentAgentId);
    } catch (const std::exception& e) {
        return makePreFailed(e.what());
    }

    // 5. Construct the execution handle, then subscribe to the child's manager
    //    events BEFORE submitting, so no terminal event is lost. The handler
    //    forwards into the execution object on the child's worker thread (via
    //    the manager forwarder). A weak_ptr capture means the handler is a
    //    no-op if the execution object is already destroyed.
    auto exec = std::make_shared<ManagerChildExecution>(m_control, childId);
    auto weakExec = std::weak_ptr<ManagerChildExecution>(exec);

    AgentEngineSubscription sub = cb->manager->subscribe(
        [weakExec](const AgentEngineEvent& ev) {
            if (auto sp = weakExec.lock()) {
                sp->onAgentEngineEvent(ev);
            }
        });
    exec->setSubscription(std::move(sub));

    // 6. Submit the prompt. If the manager rejected it (stopped / not found —
    //    not expected here since we just created the child), fail the
    //    execution immediately with cleanup.
    auto submitResult = cb->manager->submit(childId, UserRequest{request.prompt});
    if (submitResult.status != SubmitStatus::Accepted) {
        exec->markFailed("manager rejected child submit");
        return exec;
    }

    // 7. Return the handle immediately (start is non-blocking).
    return exec;
}

}  // namespace agent_engine
