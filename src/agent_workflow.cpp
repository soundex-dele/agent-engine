#include "agent_engine/agent_workflow.h"

#include <algorithm>
#include <fstream>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "utils/logger.h"
#include "agent_engine/composition/agent_runtime_dependencies.h"  // AgentRuntimeDependencies (full type for bindDependencies value + member access)
#include "agent_engine/nodes/node_creators.h"
#include "agent_engine/runtime/workflow_graph_validator.h"

namespace agent_engine {

static const std::string TAG = "AgentWorkflow";

// ============================================================================
// Construction / destruction
// ============================================================================

AgentWorkflow::AgentWorkflow(AgentConfig config)
    : m_context(std::make_shared<AgentRuntimeContext>(
          std::move(config))),
      m_engine(std::make_unique<graphflow::engine::GraphEngine>()),
      m_eventBus(nullptr),
      m_executor(std::make_unique<SerialExecutor>()) {}

AgentWorkflow::~AgentWorkflow() noexcept {
    stop();
}

// ============================================================================
// initialize
// ============================================================================

bool AgentWorkflow::initialize() {
    std::lock_guard<std::mutex> lock(m_apiMutex);
    if (m_initialized) {
        return true;
    }

    // 1. Reject empty workflowConfigFile. (A null transport throws at
    // AgentRuntimeContext construction time, so it cannot reach here.)
    if (m_context->config().workflowConfigFile.empty()) {
        LOG_ERROR(TAG, "initialize: workflow config file is empty");
        return false;
    }

    // 2. Parse the JSON file once.
    nlohmann::json graphJson;
    {
        std::ifstream file(m_context->config().workflowConfigFile);
        if (!file.is_open()) {
            LOG_ERROR(TAG, "initialize: cannot open workflow config: "
                               << m_context->config().workflowConfigFile);
            return false;
        }
        try {
            file >> graphJson;
        } catch (const std::exception& e) {
            LOG_ERROR(TAG, "initialize: failed to parse workflow JSON: "
                               << e.what());
            return false;
        }
    }

    // 3. Validate the graph structure.
    auto validationResult = WorkflowGraphValidator{}.validate(graphJson);
    if (!validationResult.ok()) {
        LOG_ERROR(TAG, "initialize: graph validation failed: "
                           << validationResult.error().message);
        return false;
    }

    // 4. GraphEngine already owns the EventBus, Blackboard, JsonGraphBuilder,
    // and instance-level NodeFactory (wired in its constructor). The shared
    // runtime (config, session, gate, dependencies) is owned by m_context and
    // injected into every node via NodeConfig.runtimeContext.
    // Register the agent-workflow node classes with THIS engine's factory.
    registerAgentWorkflowNodeClasses(*m_engine);

    // 5. Configure the per-node config builder to inject the runtime context.
    m_engine->setConfigBuilder(
        [this](const std::string& nodeClass, const nlohmann::json& nodeJson) {
            return graphflow::engine::NodeConfig::builder()
                .nodeClass(nodeClass)
                .eventBus(m_engine->eventBus())
                .blackboard(m_engine->blackboard())
                .params(nodeJson.value("params", nlohmann::json::object()))
                .nodeName(nodeJson.at("id").get<std::string>())
                .runtimeContext(m_context)
                .build();
        });

    // 6. Build the graph paths from the JSON graph. GraphEngine::loadFromJson
    // runs the builder (validate → instantiate → connect → commit) and stores
    // the resulting GraphPaths internally; returns false on build failure.
    if (!m_engine->loadFromJson(graphJson)) {
        LOG_ERROR(TAG, "initialize: GraphEngine loadFromJson failed");
        return false;
    }

    // Cache the EventBus pointer for submit/resume/cancel/stop.
    m_eventBus = m_engine->eventBus();

    // 7. Init the paths. GraphEngine::init() iterates m_paths and calls
    // init() on each (which calls each node's doInit → subscribeInputs).
    // On failure, release to clean up (GraphEngine::init does not unwind).
    if (!m_engine->init()) {
        LOG_ERROR(TAG, "initialize: GraphEngine init failed");
        m_engine->release();
        m_eventBus = nullptr;
        return false;
    }

    // 8. Install the public EventBus bridge subscriptions once.
    // Each workflow.* topic is re-published from the internal
    // WorkflowPublicEvent wrapper to per-agent subscribers via fanOutPublic.
    // Progress (streaming content/thinking deltas) is an additive fifth
    // bridge added in Task 7; it has no external consumer yet but is
    // delivered to subscribe() handlers for forward compatibility.
    auto bridgeTopic = [this](std::string_view topic) {
        m_eventBus->subscribeAll<WorkflowPublicEvent>(
            std::string(topic),
            [this](WorkflowPublicEvent& ev) {
                this->fanOutPublic(ev.event);
            });
    };
    bridgeTopic(AgentWorkflowTopics::RequestStarted);
    bridgeTopic(AgentWorkflowTopics::UserQuestion);
    bridgeTopic(AgentWorkflowTopics::ToolPermission);
    bridgeTopic(AgentWorkflowTopics::RequestCompleted);
    bridgeTopic(AgentWorkflowTopics::RequestFailed);
    bridgeTopic(AgentWorkflowTopics::Progress);
    bridgeTopic(AgentWorkflowTopics::ToolCallStarted);
    bridgeTopic(AgentWorkflowTopics::ToolCallCompleted);
    bridgeTopic(AgentWorkflowTopics::CancellationRequested);
    bridgeTopic(AgentWorkflowTopics::RequestCancelled);

    m_initialized = true;
    return true;
}

// ============================================================================
// start / stop
// ============================================================================

bool AgentWorkflow::start() {
    std::lock_guard<std::mutex> lock(m_apiMutex);
    if (m_stopped || !m_initialized) {
        return false;
    }
    if (!m_engine->start()) {   // GraphEngine::start iterates m_paths
        return false;
    }
    m_started = true;
    return true;
}

void AgentWorkflow::stop() noexcept {
    // Split-phase: admission runs under m_apiMutex (gating state flip + gate
    // stop + capture of what drain needs); drain runs OUTSIDE m_apiMutex so a
    // subscriber callback that re-enters a facade method (e.g. submit()) while
    // the worker is being joined does not deadlock on m_apiMutex.
    //
    // ---- Phase 1: admission under m_apiMutex ----
    bool firstStop = false;
    bool activeTurn = false;
    std::uint64_t gen = 0;
    graphflow::core::EventBus* bus = nullptr;
    SerialExecutor* exec = nullptr;
    try {
        std::lock_guard<std::mutex> lock(m_apiMutex);
        if (m_stopped) {
            return;
        }
        m_stopped = true;
        m_started = false;

        // Ask the gate to stop; it returns whether an active turn was
        // interrupted (and mints one stopped-failure token for it).
        StopAdmission admission = m_context->executionGate().stopWithAdmission();
        firstStop = admission.firstStop;
        activeTurn = admission.activeTurn;
        gen = admission.generation;

        // Capture stable pointers/flags needed outside the lock. The executor
        // and EventBus are guaranteed alive (owned by this/m_engine) and won't
        // be moved after initialize() — but capture raw pointers now so the
        // drain phase doesn't touch `this->` members under contention. During
        // drain every other entry point (submit/resume/cancel) sees m_stopped
        // == true and returns immediately, so member access from the drain
        // thread is safe.
        bus = m_eventBus;
        exec = m_executor.get();
    } catch (...) {
        // Swallow: stop() is noexcept. A failed admission still marks m_stopped.
        return;
    }

    // ---- Phase 2: drain + teardown OUTSIDE m_apiMutex ----
    try {
        // If an active turn was interrupted, post one CancelRequested so the
        // ErrorNode consumes the stopped-failure token and publishes exactly
        // one RequestCancelled{Stopped}. This runs on the worker, which may
        // re-enter facade methods (e.g. a subscriber calling submit()) — that
        // now succeeds without deadlocking because m_apiMutex is not held.
        if (firstStop && activeTurn && bus != nullptr && exec != nullptr) {
            exec->post([bus, gen]() {
                bus->publish<CancelRequested>(
                    std::string(AgentWorkflowTopics::Cancel),
                    CancelRequested{gen});
            });
        }

        // Drain + join the worker. Safe to call from any thread; if called
        // from within a worker task (re-entrant stop), the join is skipped to
        // avoid self-deadlock.
        if (exec != nullptr) {
            exec->stop();
        }

        // Stop + release the GraphEngine (it owns the EventBus, Blackboard,
        // and all GraphPaths). doStop stops every path's nodes; doRelease
        // closes+drains per-edge EventBuses and releases nodes. Safe direct
        // member access: any reentrant public entry has already returned
        // {Stopped} via the guard above, and this is the last thing before
        // destruction.
        if (m_engine) {
            try {
                m_engine->stop();
            } catch (...) {
                // Swallow: stop() is noexcept.
            }
            try {
                m_engine->release();
            } catch (...) {
                // Swallow: stop() is noexcept.
            }
        }
        m_eventBus = nullptr;  // engine's bus destroyed; clear cached pointer
    } catch (...) {
        // Swallow: stop() is noexcept.
    }
}

// ============================================================================
// submit / resume / cancel
// ============================================================================

SubmitResult AgentWorkflow::submit(UserRequest request) {
    std::lock_guard<std::recursive_mutex> eventLock(m_eventSequenceMutex);
    Admission<SubmitResult> admission;
    std::string requestText = request.text;
    {
        std::lock_guard<std::mutex> lock(m_apiMutex);
        if (!m_started || m_stopped) {
            return {SubmitStatus::Stopped};
        }
        admission = m_context->executionGate().trySubmit();
        if (admission.result.status != SubmitStatus::Accepted) {
            return admission.result;
        }
        if (!m_executor->post(
                [this, request = std::move(request),
                 generation = admission.generation]() {
                    m_eventBus->publish<SubmitRequested>(
                        std::string(AgentWorkflowTopics::Submit),
                        SubmitRequested{std::move(request), generation});
                })) {
            m_context->executionGate().rollbackSubmit(admission.generation);
            return {SubmitStatus::Stopped};
        }
    }

    // Enqueue the start notification before any concurrent cancel can publish
    // its notification. Worker-produced events take the same sequence mutex.
    fanOutPublic(AgentEvent{
        RequestStarted{admission.generation, std::move(requestText)}});
    return admission.result;
}

ResumeResult AgentWorkflow::resume(UserAnswer answer) {
    std::lock_guard<std::mutex> lock(m_apiMutex);
    if (!m_started || m_stopped) {
        return {ResumeStatus::Stopped};
    }
    auto admission = m_context->executionGate().tryResume();
    if (admission.result.status != ResumeStatus::Accepted) {
        return admission.result;
    }
    if (!m_executor->post(
            [this, answer = std::move(answer), generation = admission.generation]() {
                m_eventBus->publish<ResumeRequested>(
                    std::string(AgentWorkflowTopics::Resume),
                    ResumeRequested{std::move(answer), generation});
            })) {
        m_context->executionGate().rollbackResume(admission.generation);
        return {ResumeStatus::Stopped};
    }
    return admission.result;
}

CancelResult AgentWorkflow::cancel() {
    std::lock_guard<std::recursive_mutex> eventLock(m_eventSequenceMutex);
    Admission<CancelResult> admission;
    {
        std::lock_guard<std::mutex> lock(m_apiMutex);
        if (!m_started || m_stopped) {
            return {CancelStatus::Stopped};
        }
        admission = m_context->executionGate().tryCancel();
        if (admission.result.status != CancelStatus::Accepted) {
            return admission.result;
        }
        // Repeated cancellation is accepted but must not emit another public
        // event or enqueue another CancelRequested ingress message.
        if (admission.previousState == AgentExecutionState::Cancelling) {
            return admission.result;
        }
        if (!m_executor->post(
                [this, generation = admission.generation]() {
                    m_eventBus->publish<CancelRequested>(
                        std::string(AgentWorkflowTopics::Cancel),
                        CancelRequested{generation});
                })) {
            m_context->executionGate().rollbackCancel(
                admission.generation, admission.previousState);
            return {CancelStatus::Stopped};
        }
    }

    fanOutPublic(AgentEvent{CancellationRequested{admission.generation}});
    return admission.result;
}

// ============================================================================
// subagent executor binding (Task 10)
// ============================================================================

void AgentWorkflow::bindSubagentExecutor(
    std::shared_ptr<agent_engine::ISubagentExecutor> executor) {
    // Store on the runtime dependencies. The AgentRuntimeDependencies struct
    // holds the executor as a shared_ptr<ISubagentExecutor>; the manager's
    // bindSubagentExecutorToAgent_ also downcasts the AgentTool from the
    // ToolManager and calls setSubagentExecutor on it directly (Task 12).
    //
    // dependencies() now returns a REFERENCE into the shared_ptr-held object
    // (Task 4.1: AgentRuntimeContext holds the deps via shared_ptr), so the
    // field can be mutated in place — no copy-out / set-back needed.
    m_context->dependencies().subagents = std::move(executor);
}

// ============================================================================
// Claw runtime dependencies binding (Task 12)
// ============================================================================

void AgentWorkflow::bindDependencies(AgentRuntimeDependencies dependencies) {
    // Replace the context's Claw dependencies wholesale. Called by the
    // production factory after construction and before initialize() so the
    // new graph nodes can read dependencies() during their construction.
    // If bindSubagentExecutor was already called (it is, by the manager,
    // AFTER initialize()), the subagents field in `dependencies` takes
    // precedence; but the factory calls this BEFORE the manager calls
    // bindSubagentExecutor, so the manager's executor overwrites the
    // factory's (nullptr) subagents later. The ordering is:
    //   factory->create -> bindDependencies(llm/skills/tools/.../subagents=nullptr)
    //   -> initialize() -> bindSubagentExecutor(executor) -> start().
    //
    // Task 4.1: AgentRuntimeContext now stores deps as shared_ptr, so wrap
    // the value into a new shared_ptr here. bindDependencies' public
    // signature is unchanged (still takes AgentRuntimeDependencies by value);
    // the wrapping is internal.
    m_context->setDependencies(
        std::make_shared<AgentRuntimeDependencies>(std::move(dependencies)));
}

AgentRuntimeDependencies& AgentWorkflow::dependencies() noexcept {
    return m_context->dependencies();
}

// ============================================================================
// subscribe / fanOutPublic
// ============================================================================

WorkflowSubscription AgentWorkflow::subscribe(AgentEventHandler handler) {
    std::lock_guard<std::mutex> lock(m_subscribersMutex);
    std::size_t id = m_nextSubscriberId++;
    m_subscribers.push_back({id, std::move(handler)});
    AgentWorkflow* self = this;
    return WorkflowSubscription{[self, id]() {
        std::lock_guard<std::mutex> subLock(self->m_subscribersMutex);
        auto it = std::remove_if(self->m_subscribers.begin(),
                                 self->m_subscribers.end(),
                                 [id](const Subscriber& s) { return s.id == id; });
        self->m_subscribers.erase(it, self->m_subscribers.end());
    }};
}

void AgentWorkflow::fanOutPublic(const AgentEvent& event) {
    std::lock_guard<std::recursive_mutex> eventLock(m_eventSequenceMutex);
    // Copy the subscriber list under the lock, then invoke each handler
    // OUTSIDE the lock so a handler cannot recursively deadlock against
    // m_subscribersMutex.
    std::vector<AgentEventHandler> toNotify;
    {
        std::lock_guard<std::mutex> lock(m_subscribersMutex);
        toNotify.reserve(m_subscribers.size());
        for (const auto& s : m_subscribers) {
            toNotify.push_back(s.handler);
        }
    }
    for (const auto& handler : toNotify) {
        if (handler) {
            try {
                handler(event);
            } catch (...) {
                // Subscribers observe execution; they cannot fail it.
            }
        }
    }
}

}  // namespace agent_engine
