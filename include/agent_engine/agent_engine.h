#ifndef AGENT_ENGINE_AGENT_ENGINE_H
#define AGENT_ENGINE_AGENT_ENGINE_H

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include "agent_engine/agent_workflow.h"
#include "agent_engine/agent_config.h"
#include "agent_engine/runtime/workflow_api_types.h"  // SubmitResult, ResumeResult, CancelResult, UserAnswer
#include "agent_engine/protocol/result.h"      // AgentWorkflowException, ErrorCode
#include "agent_engine/runtime/agent_events.h"  // AgentId, AgentEngineEvent, AgentEngineEventHandler, AgentEngineSubscription, AgentEvent, WorkflowSubscription, UserRequest

namespace agent_engine {

class EngineSubagentExecutor;
struct ToolExecutionContext;

// Callback-backed tool installed by the production composition root. The
// stable API facade maps its flat ApiToolDefinition/ApiToolResult types onto
// this internal contract; Python never sees these engine-internal types.
struct ExternalToolDefinition {
    std::string name;
    std::string description;
    std::string inputSchema;
    PermissionLevel permission = PermissionLevel::SAFE;
    bool concurrencySafe = false;
    bool readOnly = false;
};

using ExternalToolHandler = std::function<ToolResult(
    const std::string&, const ToolExecutionContext&)>;

// ============================================================================
// IAgentFactory
// ============================================================================
//
// Abstract factory that creates a single AgentWorkflow instance from a config.
// The manager depends on this interface (not on concrete OpenAIChatTransport
// wiring) so that:
//   - Production code uses ProductionAgentFactory, which builds the real
//     OpenAIChatTransport (key from OPENAI_API_KEY) + default tool wiring.
//   - Tests/scripted runs inject a fake factory returning scripted workflows.
//
// The factory does NOT call initialize()/start() — that is the manager's
// responsibility in createAgent(), so that a failure in either step can be
// surfaced as an AgentWorkflowException rather than a half-built instance
// entering the map.
class IAgentFactory {
public:
    virtual ~IAgentFactory() = default;

    // Create a fresh, uninitialized AgentWorkflow. May throw
    // AgentWorkflowException on configuration failure (e.g. missing
    // OPENAI_API_KEY). Returning null is treated as a configuration failure
    // by the caller.
    virtual std::shared_ptr<AgentWorkflow> create(const AgentConfig& config) = 0;
};

// ============================================================================
// Credentials
// ============================================================================
//
// Optional provider credentials injected at agent-creation time (by the
// agent_engine_api facade / Python SDK), kept OUT of AgentConfig so secrets
// never ride in the behavior config. Empty fields fall back to the environment
// (ANTHROPIC_API_KEY / OPENAI_API_KEY, and config.llm.baseUrl / config model).
//
// One factory is shared by all agents under an AgentEngine (root + subagent
// children), so all agents in a manager inherit the same credentials — which
// is the desired semantics: a subagent uses its parent's provider/key. Per-
// agent-different credentials within a single manager is not supported.
struct Credentials {
    std::string apiKey;
    std::string baseUrl;
    std::string model;
};

// ============================================================================
// ProductionAgentFactory
// ============================================================================
//
// Builds a production AgentWorkflow backed by the real LLM provider. The API
// key resolves in this order: (1) an explicit Credentials override set via
// setCredentials() (used by the Python SDK / API facade), (2) the
// OPENAI_API_KEY / ANTHROPIC_API_KEY environment variable. If neither is
// present, create() throws AgentWorkflowException with ErrorCode::MissingApiKey.
// The built-in tool set (including ask_user) is registered with the ToolManager
// via registerDefaultTools.
class ProductionAgentFactory : public IAgentFactory {
public:
    // Set explicit provider credentials used by the next create() call,
    // overriding the environment. Empty fields fall back to env/config.
    void setCredentials(Credentials c);

    // Register a callback-backed tool for every subsequently-created agent.
    // Returns an empty string on success or a user-facing validation error.
    std::string registerExternalTool(ExternalToolDefinition definition,
                                     ExternalToolHandler handler);

    // Create a production AgentWorkflow. Throws AgentWorkflowException
    // (ErrorCode::MissingApiKey) when no key is available (neither
    // setCredentials nor the env var is set) on the real path.
    std::shared_ptr<AgentWorkflow> create(const AgentConfig& config) override;

private:
    struct ExternalToolRegistration {
        ExternalToolDefinition definition;
        ExternalToolHandler handler;
    };

    std::mutex registryMutex_;
    Credentials creds_;
    std::vector<ExternalToolRegistration> externalTools_;
};

// ============================================================================
// AgentEngine
// ============================================================================
//
// Production AgentEngine. Owns a map of {AgentId -> AgentWorkflow}
// plus the per-agent subscription handle, and a list of manager-level
// subscribers. A single mutex guards the map, the subscriber list, and the
// m_stopped flag.
//
// Routing is lock-minimized: the map lock is released BEFORE delegating to a
// workflow so one agent's (potentially blocking) model call does not stall
// another agent's submit/resume/cancel entry.
class AgentEngine {
public:
    // ------------------------------------------------------------------------
    // ControlBlock (internal — Task 10)
    // ------------------------------------------------------------------------
    // Lifetime guard shared with the per-agent EngineSubagentExecutor. The
    // manager owns a shared_ptr<ControlBlock> (created in the ctor); the
    // executor holds a weak_ptr. When the manager is destroyed, the
    // ControlBlock is destroyed, the weak_ptr expires, and an in-flight
    // AgentTool call sees "manager destroyed" without dereferencing the
    // manager.
    //
    // `stopped` is flipped in stop() (before the workflows are joined) so a
    // waiting AgentTool call observes the stop promptly via the flag rather
    // than blocking on a child whose manager is winding down.
    //
    // `manager` is a raw back-pointer: it is valid for the manager's entire
    // lifetime, and the ControlBlock is destroyed only inside the manager's
    // destructor (after stop() has run). An executor that locks the weak_ptr
    // and observes !stopped may safely dereference `manager`, because the
    // ControlBlock being alive implies its owning manager has not begun
    // destruction.
    struct ControlBlock {
        std::atomic<bool> stopped{false};
        AgentEngine* manager;
    };

    // Construct with a factory that produces AgentWorkflow instances. The
    // manager does not start any agents until createAgent() is called.
    explicit AgentEngine(std::shared_ptr<IAgentFactory> factory);

    // Calls stop() to cancel/stop every owned agent and join all futures.
    ~AgentEngine() noexcept;

    AgentEngine(const AgentEngine&) = delete;
    AgentEngine& operator=(const AgentEngine&) = delete;
    AgentEngine(AgentEngine&&) = delete;
    AgentEngine& operator=(AgentEngine&&) = delete;

    AgentId createAgent(const AgentConfig& config);
    DestroyResult destroyAgent(const AgentId& agentId);
    SubmitResult submit(const AgentId& agentId, UserRequest request);
    ResumeResult resume(const AgentId& agentId, UserAnswer answer);
    CancelResult cancel(const AgentId& agentId);
    AgentEngineSubscription subscribe(AgentEngineEventHandler handler);
    void stop() noexcept;

private:
    friend class EngineSubagentExecutor;

    // A managed agent entry: the workflow plus the subscription handle that
    // routes its public AgentEvents back to forwardEvent(). The handle is
    // kept alive for the lifetime of the entry so events are not lost.
    struct AgentEntry {
        std::shared_ptr<AgentWorkflow> workflow;
        WorkflowSubscription subscription;
    };

    // Forward a public AgentEvent from an agent to every manager-level
    // subscriber, wrapped in a AgentEngineEvent tagged with the agent's id.
    // Copies the subscriber list under the lock and invokes each handler
    // OUTSIDE the lock.
    void emitEvent(const AgentId& id, AgentEvent event) noexcept;

    // Bind a EngineSubagentExecutor (backed by this manager's ControlBlock +
    // the agent's config + maxAgentDepth) to the agent's runtime dependencies
    // via AgentWorkflow::bindSubagentExecutor. Called from createAgent after
    // initialize(), before start(). Internal; does not change the public
    // createAgent signature. (Task 12 will additionally wire the executor into
    // the agent's ToolManager via registerDefaultTools; until then the
    // executor is set on dependencies().subagents but the AgentTool may still
    // see null.)
    void bindSubagentExecutorToAgent_(const AgentId& id,
                                      AgentWorkflow& workflow,
                                      const AgentConfig& config);
    AgentId createAgent_(const AgentConfig& config,
                         std::optional<AgentId> parentAgentId);
    DestroyResult destroyAgent_(const AgentId& agentId,
                                AgentDestroyReason reason);

    // Look up an agent's authoritative recursion depth (dependencies().depth)
    // under m_mutex. Returns 0 if the agent is not found. Used by
    // EngineSubagentExecutor to enforce maxAgentDepth from the parent runtime's
    // depth — never trusting model-supplied depth.
    int depthOf_(const AgentId& id);

    std::shared_ptr<IAgentFactory> m_factory;
    // Lifetime guard shared with per-agent EngineSubagentExecutor instances.
    // Created in the ctor; `stopped` is flipped in stop(). Owned here so an
    // executor's weak_ptr expires exactly when this manager is destroyed.
    std::shared_ptr<ControlBlock> m_controlBlock;
    std::mutex m_mutex;  // guards m_workflows, m_subscribers, m_stopped
    std::unordered_map<AgentId, AgentEntry> m_workflows;
    // Manager-level subscribers. Stored as shared_ptr so the unsubscribe
    // handle can erase by identity (std::function is not equality-comparable).
    std::vector<std::shared_ptr<AgentEngineEventHandler>> m_subscribers;
    std::deque<AgentEngineEvent> m_eventQueue;
    bool m_dispatchingEvents = false;
    bool m_stopped = false;
};

}  // namespace agent_engine
#endif  // AGENT_ENGINE_AGENT_ENGINE_H
