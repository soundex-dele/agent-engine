#ifndef AGENT_WORKFLOW_AGENT_WORKFLOW_H
#define AGENT_WORKFLOW_AGENT_WORKFLOW_H

#include <memory>
#include <mutex>
#include <vector>

#include "engine/graph_engine.h"   // graphflow::engine::GraphEngine (owns EventBus/Blackboard/JsonGraphBuilder/GraphPath)
#include "agent_engine/agent_config.h"
#include "agent_engine/runtime/agent_events.h"  // AgentEventHandler, WorkflowSubscription, AgentEvent, UserRequest, AgentWorkflowTopics, WorkflowPublicEvent
#include "agent_engine/runtime/agent_execution_gate.h"
#include "agent_engine/runtime/agent_runtime_context.h"
#include "agent_engine/runtime/agent_session_state.h"
#include "agent_engine/runtime/serial_executor.h"
#include "agent_engine/runtime/workflow_api_types.h"  // SubmitResult, ResumeResult, CancelResult, UserAnswer
#include "agent_engine/tools/subagent_executor.h"  // agent_engine::ISubagentExecutor

namespace agent_engine {

// ============================================================================
// AgentWorkflow
// ============================================================================
//
// The session-scoped facade over the agent-workflow node graph. Owns a
// graphflow::engine::GraphEngine (which in turn owns the EventBus, Blackboard,
// JsonGraphBuilder, instance-level NodeFactory, and the assembled GraphPaths),
// an AgentExecutionGate, and a SerialExecutor. It does NOT own the node
// instances directly — the GraphEngine's JsonGraphBuilder constructs them from
// the authoritative JSON graph and wires their per-edge EventBus
// subscriptions.
//
// Concurrency model
// ------------------
//   - submit() performs the gate admission (Idle-check + generation bump)
//     synchronously under m_apiMutex, then POSTS the SubmitRequested ingress
//     event onto the serial executor. This makes the Busy/Stopped decision
//     synchronous on the caller thread while running the turn on one worker.
//   - The nodes run on the worker thread (the executor posts ingress events
//     there; the EventBus dispatches synchronously within the publish call).
//     The whole turn runs on one worker thread, so re-entrant synchronous
//     dispatch is correct and serial.
//   - resume() / cancel() admit through the gate then post ResumeRequested /
//     CancelRequested onto the executor (for resume, the gate must be
//     WaitingForUser; for cancel, Running or WaitingForUser).
//   - The public EventBus bridge subscribes once per workflow.* topic and
//     fans out to the local subscriber list.
//
// Lifecycle / turn semantics
// ---------------------------
//   - One active turn per instance: a second submit() while Running returns
//     {SubmitStatus::Busy} (not queued).
//   - Successful turns retain history (commitTurn keeps messages);
//     failed/cancelled turns roll back to the snapshot (rollbackTurn).
//   - stop() is idempotent, drains/joins the executor, and routes one
//     CancelRequested so ErrorNode publishes RequestFailed{Stopped}.
//     The destructor calls stop().
//   - stop() is idempotent and noexcept. It runs in two phases: admission
//     (under m_apiMutex: flip m_stopped, stop the gate, capture what drain
//     needs) and drain (OUTSIDE m_apiMutex: post the one CancelRequested for
//     an interrupted active turn, join the executor, stop/release every
//     pipeline, clear the EventBus). Splitting the phases is what lets a
//     subscriber callback that re-enters a facade method while the worker is
//     being joined succeed instead of deadlocking on m_apiMutex. The
//     destructor calls stop().
class AgentWorkflow {
public:
    AgentWorkflow(AgentConfig config);

    ~AgentWorkflow() noexcept;

    AgentWorkflow(const AgentWorkflow&) = delete;
    AgentWorkflow& operator=(const AgentWorkflow&) = delete;
    AgentWorkflow(AgentWorkflow&&) = delete;
    AgentWorkflow& operator=(AgentWorkflow&&) = delete;

    // Parse + validate the workflow JSON, create the EventBus, Blackboard,
    // gate, populate the Blackboard with shared resources, register the node
    // classes, and build the pipelines. Returns false on any failure (logged).
    bool initialize();

    // Start every pipeline. Returns false if already stopped.
    bool start();

    // Stop accepting submissions, drain/join the executor, stop/release every
    // pipeline, clear the EventBus. Idempotent and noexcept. Split-phase:
    // admission under m_apiMutex, drain outside m_apiMutex so a reentrant
    // subscriber callback during drain does not deadlock on m_apiMutex.
    void stop() noexcept;

    SubmitResult submit(UserRequest request);
    ResumeResult resume(UserAnswer answer);
    CancelResult cancel();

    WorkflowSubscription subscribe(AgentEventHandler handler);

    // Internal binding hook (Task 10): store a EngineSubagentExecutor (or any
    // agent_engine::ISubagentExecutor) on this workflow's runtime
    // dependencies so the agent's AgentTool can launch children through the
    // bound executor. Called by AgentEngine::createAgent after
    // initialize() and before start(). This is NOT on the public
    // AgentEngine interface and does not change any public
    // signature; the executor only reaches the AgentTool once Task 12 calls
    // registerDefaultTools with dependencies().subagents.
    void bindSubagentExecutor(std::shared_ptr<agent_engine::ISubagentExecutor> executor);

    // Internal binding hook (Task 12): set the full Claw runtime dependencies
    // (LLMManager, SkillsManager, PermissionManager, ToolManager,
    // ToolOrchestrator, TranscriptStore, and optionally subagents) on this
    // workflow's runtime context. Called by ProductionAgentFactory::create
    // AFTER the AgentWorkflow is constructed but BEFORE initialize() so the
    // new graph nodes (ClawLLMNode, ToolOrchestrationNode, etc.) can read
    // dependencies() during construction. This is NOT on the public
    // AgentEngine interface and does not change any public
    // signature.
    void bindDependencies(AgentRuntimeDependencies dependencies);

    // Internal accessor (Task 12): read the Claw runtime dependencies. Used by
    // AgentEngine::bindSubagentExecutorToAgent_ to retrieve the
    // ToolManager (so it can downcast the AgentTool and set the executor on it
    // AFTER registerDefaultTools was called with nullptr by the factory). This
    // is NOT on the public AgentEngine interface.
    AgentRuntimeDependencies& dependencies() noexcept;

private:
    // Fan out a public AgentEvent to every local subscriber (copy under
    // m_subscribersMutex, invoke outside the lock).
    void fanOutPublic(const AgentEvent& event);

    // ---- Owned resources ----
    std::shared_ptr<AgentRuntimeContext> m_context;

    // GraphEngine owns the EventBus, Blackboard, JsonGraphBuilder, NodeFactory,
    // and the assembled GraphPaths. It replaces VideoPlayer's bus_impl
    // JsonPipelineBuilder + vector<PubSubPipeline> + standalone
    // EventBus/Blackboard.
    std::unique_ptr<graphflow::engine::GraphEngine> m_engine;
    // Non-owning cache of m_engine->eventBus() for submit/resume/cancel/stop.
    graphflow::core::EventBus* m_eventBus = nullptr;
    std::unique_ptr<SerialExecutor> m_executor;

    // ---- Public-entry serialization ----
    std::mutex m_apiMutex;
    // Orders public events against submit/cancel admission. Recursive so an
    // observer may safely re-enter this workflow through AgentEngine.
    std::recursive_mutex m_eventSequenceMutex;
    bool m_initialized = false;
    bool m_started = false;
    bool m_stopped = false;

    // ---- Subscriber storage ----
    std::mutex m_subscribersMutex;
    struct Subscriber {
        std::size_t id;
        AgentEventHandler handler;
    };
    std::vector<Subscriber> m_subscribers;
    std::size_t m_nextSubscriberId = 0;
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_AGENT_WORKFLOW_H
