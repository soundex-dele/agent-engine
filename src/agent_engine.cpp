#include "agent_engine/agent_engine.h"

#include <cstdlib>
#include <future>
#include <memory>
#include <stdexcept>
#include <unordered_set>
#include <utility>
#include <vector>

#include "agent_engine/runtime/agent_id_generator.h"     // AgentIdGenerator
#include "agent_engine/runtime/engine_subagent_executor.h"  // EngineSubagentExecutor

// ---- Claw runtime wiring includes ----------------------------------------
#include "agent_engine/composition/agent_runtime_dependencies.h"  // AgentRuntimeDependencies (the composition struct)
#include "agent_engine/llm/llm_manager.h"  // agent_engine::LLMManager
#include "agent_engine/llm/providers/anthropic_provider.h"
#include "agent_engine/llm/providers/fake_llm_provider.h"  // agent_engine::FakeLLMProvider
#include "agent_engine/llm/providers/openai_llm_provider.h"  // agent_engine::OpenAILlmProvider
#include "agent_engine/skills/bundled_skills.h"  // initBundledSkills
#include "agent_engine/skills/skills_manager.h"  // agent_engine::SkillsManager
#include "agent_engine/tools/agent_tool.h"  // agent_engine::AgentTool
#include "agent_engine/composition/default_tool_wiring.h"  // registerDefaultTools
#include "agent_engine/tools/permission_manager.h"  // agent_engine::PermissionManager
#include "agent_engine/tools/tool_manager.h"  // agent_engine::ToolManager
#include "agent_engine/tools/tool_orchestrator.h"  // agent_engine::ToolOrchestrator
#include "agent_engine/runtime/transcript_store.h"  // TranscriptStore

namespace agent_engine {

namespace {

class ExternalCallbackTool final : public Tool {
public:
    ExternalCallbackTool(ExternalToolDefinition definition,
                         ExternalToolHandler handler)
        : definition_(std::move(definition)), handler_(std::move(handler)) {}

    Info getInfo() const override {
        return Info{definition_.name, definition_.description,
                    definition_.inputSchema, definition_.permission,
                    definition_.permission != PermissionLevel::SAFE};
    }

    Future<ToolResult> execute(const std::string& inputJson) override {
        return executeWithContext(inputJson, ToolExecutionContext{});
    }

    Future<ToolResult> executeWithContext(
        const std::string& inputJson,
        const ToolExecutionContext& context) override {
        Future<ToolResult> future;
        ToolResult result;
        result.tool_name = definition_.name;
        if (context.isCancellationRequested()) {
            result.success = false;
            result.error_message = "Tool execution cancelled";
            future.set(std::move(result));
            return future;
        }
        try {
            result = handler_(inputJson, context);
            result.tool_name = definition_.name;
        } catch (const std::exception& e) {
            result.success = false;
            result.error_message = e.what();
        } catch (...) {
            result.success = false;
            result.error_message = "External tool callback failed";
        }
        if (context.isCancellationRequested()) {
            result.success = false;
            result.result.clear();
            result.error_message = "Tool execution cancelled";
        }
        future.set(std::move(result));
        return future;
    }

    bool isConcurrencySafe() const override {
        return definition_.concurrencySafe;
    }

    bool isReadOnly() const override { return definition_.readOnly; }

private:
    ExternalToolDefinition definition_;
    ExternalToolHandler handler_;
};

const std::unordered_set<std::string>& reservedToolNames() {
    static const std::unordered_set<std::string> names{
        "Read", "Write", "Agent", "TodoWrite", "AskUserQuestion",
        "Bash", "Edit", "Glob", "Grep", "Skill"};
    return names;
}

}  // namespace

// ============================================================================
// ProductionAgentFactory
// ============================================================================
//
// The composition root: constructs the full Claw runtime (LLMManager +
// provider, SkillsManager, PermissionManager, ToolManager, ToolOrchestrator,
// optional TranscriptStore), calls registerDefaultTools, packages everything
// into an AgentRuntimeDependencies, and calls workflow->bindDependencies(...)
// so the graph nodes (ClawLLMNode, ToolHandlingNode, etc.) can read them
// during initialize().
//
// LLM provider selection: fake path registers FakeLLMProvider; production
// path registers OpenAILlmProvider (a native LLMProvider implementation over
// IHttpClient + retry — no transport/adapter split). The provider name comes
// from config.llm.provider (openai/anthropic/fake).
//
// The subagent executor is passed as nullptr to registerDefaultTools here; the
// manager's bindSubagentExecutorToAgent_ retrieves the AgentTool from the
// ToolManager and calls setSubagentExecutor(executor) on it after initialize(),
// completing the child-delegation wiring.

void ProductionAgentFactory::setCredentials(Credentials c) {
    std::lock_guard<std::mutex> lock(registryMutex_);
    creds_ = std::move(c);
}

std::string ProductionAgentFactory::registerExternalTool(
    ExternalToolDefinition definition, ExternalToolHandler handler) {
    if (definition.name.empty()) return "tool name must not be empty";
    if (definition.description.empty()) return "tool description must not be empty";
    if (definition.inputSchema.empty()) return "tool input schema must not be empty";
    if (!handler) return "tool handler must not be empty";
    const auto schema = nlohmann::json::parse(
        definition.inputSchema, nullptr, false);
    if (schema.is_discarded() || !schema.is_object()) {
        return "tool input schema must be a JSON object";
    }
    if (reservedToolNames().count(definition.name) != 0) {
        return "tool name conflicts with a built-in tool: " + definition.name;
    }

    std::lock_guard<std::mutex> lock(registryMutex_);
    for (const auto& registered : externalTools_) {
        if (registered.definition.name == definition.name) {
            return "tool already registered: " + definition.name;
        }
    }
    externalTools_.push_back(
        ExternalToolRegistration{std::move(definition), std::move(handler)});
    return {};
}

std::shared_ptr<AgentWorkflow> ProductionAgentFactory::create(
    const AgentConfig& config) {

    Credentials credentials;
    std::vector<ExternalToolRegistration> externalTools;
    {
        std::lock_guard<std::mutex> lock(registryMutex_);
        credentials = creds_;
        externalTools = externalTools_;
    }

    // ---- LLMManager (the workflow's sole LLM path) -------------------------
    // ClawLLMNode reads dependencies().llm. No IChatCompletionTransport /
    // adapter anymore.
    auto llm = std::make_shared<agent_engine::LLMManager>();

    const std::string providerName =
        config.fakeProvider ? "fake" : config.llm.provider;
    if (providerName == "fake") {
        // Fake path: no network, no API key.
        auto fakeProvider = std::make_unique<agent_engine::FakeLLMProvider>();
        llm->registerProvider("fake", std::move(fakeProvider));
        llm->setDefaultProvider("fake");
    } else {
        // Production path: resolve credentials. The API key comes from (1) an
        // explicit Credentials override set via setCredentials() (used by the
        // Python SDK / API facade), or (2) the environment. The config never
        // carries the key (by design), so the factory is the only place it is
        // read. base_url / model likewise prefer the Credentials override and
        // fall back to config.llm.baseUrl / config model.
        const bool useAnthropic = providerName == "anthropic";

        std::string apiKey = credentials.apiKey;
        if (apiKey.empty()) {
            const char* keyName =
                useAnthropic ? "ANTHROPIC_API_KEY" : "OPENAI_API_KEY";
            const char* envKey = std::getenv(keyName);
            if (envKey == nullptr || envKey[0] == '\0') {
                throw AgentWorkflowException(std::string(keyName) + " not set",
                                             ErrorCode::MissingApiKey);
            }
            apiKey = envKey;
        }

        agent_engine::LLMProvider::Config providerConfig;
        providerConfig.api_key = apiKey;
        providerConfig.base_url = !credentials.baseUrl.empty()
                                      ? credentials.baseUrl
                                      : config.llm.baseUrl;
        providerConfig.model = !credentials.model.empty()
                                   ? credentials.model
                                   : (!config.llm.model.empty()
                                          ? config.llm.model
                                          : config.model);
        providerConfig.max_tokens = config.maxCompletionTokens;
        providerConfig.timeout_seconds = config.timeoutMs / 1000;

        if (useAnthropic) {
            auto provider =
                std::make_unique<agent_engine::AnthropicProvider>(
                    providerConfig);
            llm->registerProvider("anthropic", std::move(provider));
            llm->setDefaultProvider("anthropic");
        } else {
            auto provider =
                std::make_unique<agent_engine::OpenAILlmProvider>(
                    providerConfig);
            llm->registerProvider("openai", std::move(provider));
            llm->setDefaultProvider("openai");
        }
    }

    // ---- SkillsManager (best-effort load) ----------------------------------
    auto skills = std::make_shared<agent_engine::SkillsManager>();

    // Resolve the skills directory. An explicit config value wins; otherwise
    // fall back to the user-local default ~/.graphflow/skills (USERPROFILE on
    // Windows, HOME elsewhere) so skills work out of the box without config.
    std::string skillsDir = config.skills.directory;
    if (skillsDir.empty()) {
        const char* home = std::getenv("USERPROFILE");
        if (home == nullptr || home[0] == '\0') {
            home = std::getenv("HOME");
        }
        if (home != nullptr && home[0] != '\0') {
            skillsDir = std::string(home) + "/.graphflow/skills";
        }
    }

    if (config.skills.enabled && !skillsDir.empty()) {
        // Best-effort: a missing/unreadable directory is a nonfatal warning;
        // skills are optional and a failed load must not block the workflow.
        try {
            skills->loadFromDirectory(skillsDir);
        } catch (...) {
            // Swallow: skill-load failures are nonfatal observations.
        }
    }

    // Always load bundled (compiled-in) skills (verify, debug, ...) so the
    // built-in set is available even when the filesystem directory is empty or
    // missing. Gated on skills.enabled like the filesystem load above.
    //
    // initBundledSkills() explicitly populates BundledSkillRegistry. It must be
    // called rather than relying on static self-registration: agent_engine is a
    // static library, so the linker drops per-file static Registrars whose
    // symbols are unreferenced. Calling it here anchors the defining TU so the
    // registration always runs, then loadBundledSkills() copies the registry
    // into this manager.
    if (config.skills.enabled) {
        try {
            agent_engine::initBundledSkills();
            skills->loadBundledSkills();
        } catch (...) {
            // Swallow: bundled-skill registration is nonfatal.
        }
    }

    // ---- PermissionManager -------------------------------------------------
    auto permissions = std::make_shared<agent_engine::PermissionManager>();
    // If permissions are disabled in the config, bypass all checks.
    permissions->setBypassMode(!config.tools.permissions);

    // ---- ToolManager + registerDefaultTools --------------------------------
    // The ToolManager ctor takes a PermissionManager (shared ownership).
    auto tools = std::make_shared<agent_engine::ToolManager>(permissions);
    // Register the canonical built-in tool set. The subagent executor is
    // nullptr here; the manager's bindSubagentExecutorToAgent_ retrieves the
    // AgentTool from this ToolManager and calls setSubagentExecutor(executor)
    // on it after initialize(), completing the child-delegation wiring.
    agent_engine::registerDefaultTools(*tools, skills,
                                            /*subagent_executor=*/nullptr);
    for (const auto& registration : externalTools) {
        tools->registerTool(
            registration.definition.name,
            std::make_unique<ExternalCallbackTool>(registration.definition,
                                                   registration.handler),
            registration.definition.permission);
    }

    // ---- ToolOrchestrator --------------------------------------------------
    agent_engine::ToolOrchestrator::Config orchConfig;
    orchConfig.max_concurrent = config.tools.maxConcurrent;
    orchConfig.timeout = std::chrono::milliseconds(config.tools.timeoutMs);
    orchConfig.total_timeout =
        std::chrono::milliseconds(config.tools.totalTimeoutMs);
    auto orchestrator =
        std::make_shared<agent_engine::ToolOrchestrator>(tools, orchConfig);

    // ---- TranscriptStore (optional persistence side-channel) ---------------
    std::shared_ptr<TranscriptStore> transcripts;
    if (config.persistence.enabled && !config.persistence.directory.empty()) {
        transcripts = std::make_shared<TranscriptStore>(
            config.persistence.directory);
    }

    // ---- Construct the workflow -------------------------------------------
    auto workflow = std::make_shared<AgentWorkflow>(config);

    // ---- Bind the full Claw dependencies (before initialize) --------------
    AgentRuntimeDependencies deps;
    deps.llm = llm;
    deps.skills = skills;
    deps.permissions = permissions;
    deps.tools = tools;
    deps.orchestrator = orchestrator;
    deps.transcripts = transcripts;
    // deps.subagents is left null here; the manager sets it via
    // bindSubagentExecutor after initialize().
    workflow->bindDependencies(std::move(deps));

    return workflow;
}

// ============================================================================
// AgentEngine
// ============================================================================

AgentEngine::AgentEngine(std::shared_ptr<IAgentFactory> factory)
    : m_factory(std::move(factory)),
      m_controlBlock(std::make_shared<ControlBlock>()) {
    if (!m_factory) {
        throw AgentWorkflowException(
            "agent factory must not be null",
            ErrorCode::InvalidConfiguration);
    }
    m_controlBlock->manager = this;
}

AgentEngine::~AgentEngine() noexcept {
    stop();
}

AgentId AgentEngine::createAgent(const AgentConfig& config) {
    return createAgent_(config, std::nullopt);
}

AgentId AgentEngine::createAgent_(
    const AgentConfig& config,
    std::optional<AgentId> parentAgentId) {
    auto validation = config.validate();
    if (!validation.ok()) {
        throw AgentWorkflowException(
            validation.error().message,
            validation.error().code);
    }
    // Step 1: reject when the manager is already stopped.
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopped) {
            throw AgentWorkflowException("manager stopped");
        }
    }

    // Step 2: generate a fresh agent id (UUID v4).
    AgentId id = AgentIdGenerator::generate();

    // Step 3: ask the factory to build a workflow. A null result is a
    // configuration failure. The factory may itself throw (e.g. missing API
    // key) — let that propagate as-is.
    auto workflow = m_factory->create(config);
    if (workflow == nullptr) {
        throw AgentWorkflowException("factory returned null", ErrorCode::InvalidConfiguration);
    }

    // Step 4: initialize the workflow. On failure, stop() the half-built
    // instance (no-op if idle) and surface the error.
    if (!workflow->initialize()) {
        workflow->stop();
        throw AgentWorkflowException("workflow initialize failed", ErrorCode::InvalidConfiguration);
    }

    // Stamp this agent's authoritative recursion depth: a child inherits
    // parent depth + 1; a top-level agent stays at 0 (the struct default).
    // The depth is immutable after this point; QueryInitializationNode copies
    // it onto the turn context, and EngineSubagentExecutor reads the parent
    // agent's depth to enforce maxAgentDepth. depthOf_ takes m_mutex itself,
    // and we hold no lock here, so this is deadlock-free.
    if (parentAgentId.has_value()) {
        workflow->dependencies().depth = depthOf_(*parentAgentId) + 1;
    }

    // Step 4.5 (Task 10): bind a EngineSubagentExecutor backed by this
    // manager's ControlBlock + the agent's config + maxAgentDepth to the
    // agent's runtime dependencies. The executor lets the agent's AgentTool
    // (when wired by Task 12's registerDefaultTools) launch children through
    // THIS manager, with bounded depth and safe manager-lifetime handling.
    // Done after initialize() (the runtime context exists) and before
    // start()/subscribe() (no turn is running yet). Internal wiring; the
    // public createAgent signature is unchanged.
    bindSubagentExecutorToAgent_(id, *workflow, config);

    // Step 5: subscribe BEFORE inserting so no public event is lost. Capture
    // the agent id by value; forwardEvent attaches it to every AgentEngineEvent.
    // If any subsequent step fails, the subscription handle is released by
    // AgentEntry's destructor (or explicitly below).
    AgentEntry entry;
    entry.workflow = workflow;
    entry.subscription = workflow->subscribe(
        [this, id](const AgentEvent& ev) { this->emitEvent(id, ev); });

    // Step 6: start the workflow. On failure, release the subscription (by
    // letting the local entry go out of scope after stop()) and surface the
    // error.
    if (!workflow->start()) {
        entry.subscription.unsubscribe();
        workflow->stop();
        throw AgentWorkflowException("workflow start failed", ErrorCode::InvalidConfiguration);
    }

    // Step 7: insert into the map under lock. Only a fully-initialized and
    // started instance enters the map, so lookups never resolve to a
    // half-built agent. If the manager was stopped concurrently, tear down
    // the freshly-started workflow and surface the failure. The UUID-v4
    // collision path is made structurally impossible by a count() check
    // under the same lock (no concurrent insert can interpose).
    bool inserted = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_stopped && m_workflows.count(id) == 0) {
            m_workflows[id] = std::move(entry);
            inserted = true;
        }
    }

    if (!inserted) {
        // Manager was stopped concurrently (collision is impossible per the
        // count() guard above). Tear down outside the lock: entry was NOT
        // moved (we skipped the assignment), so its subscription handle is
        // still valid and can be released explicitly.
        entry.subscription.unsubscribe();
        workflow->cancel();
        workflow->stop();
        throw AgentWorkflowException("manager stopped");
    }
    emitEvent(id, AgentEvent{AgentCreated{std::move(parentAgentId)}});
    return id;
}

int AgentEngine::depthOf_(const AgentId& id) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_workflows.find(id);
    return it != m_workflows.end()
               ? it->second.workflow->dependencies().depth
               : 0;
}

DestroyResult AgentEngine::destroyAgent(const AgentId& agentId) {
    return destroyAgent_(agentId, AgentDestroyReason::Explicit);
}

DestroyResult AgentEngine::destroyAgent_(
    const AgentId& agentId,
    AgentDestroyReason reason) {
    // Step 1: find + remove under lock; move the entry into locals.
    AgentEntry entry;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopped) {
            return {DestroyStatus::Stopped};
        }
        auto it = m_workflows.find(agentId);
        if (it == m_workflows.end()) {
            return {DestroyStatus::AgentNotFound};
        }
        entry = std::move(it->second);
        m_workflows.erase(it);
    }

    // Step 2: release the lock, then cancel + stop the workflow. The local
    // AgentEntry's destructor releases the subscription handle (unsubscribe)
    // when it goes out of scope at the end of this function.
    entry.workflow->stop();
    emitEvent(agentId, AgentEvent{AgentDestroyed{reason}});
    entry.subscription.unsubscribe();

    return {DestroyStatus::Accepted};
}

SubmitResult AgentEngine::submit(const AgentId& agentId, UserRequest request) {
    std::shared_ptr<AgentWorkflow> workflow;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopped) {
            return {SubmitStatus::Stopped};
        }
        auto it = m_workflows.find(agentId);
        if (it == m_workflows.end()) {
            return {SubmitStatus::AgentNotFound};
        }
        workflow = it->second.workflow;
    }
    // Delegate outside the lock so one agent's model call does not block
    // another agent's entry.
    return workflow->submit(std::move(request));
}

ResumeResult AgentEngine::resume(const AgentId& agentId, UserAnswer answer) {
    std::shared_ptr<AgentWorkflow> workflow;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopped) {
            return {ResumeStatus::Stopped};
        }
        auto it = m_workflows.find(agentId);
        if (it == m_workflows.end()) {
            return {ResumeStatus::AgentNotFound};
        }
        workflow = it->second.workflow;
    }
    return workflow->resume(std::move(answer));
}

CancelResult AgentEngine::cancel(const AgentId& agentId) {
    std::shared_ptr<AgentWorkflow> workflow;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopped) {
            return {CancelStatus::Stopped};
        }
        auto it = m_workflows.find(agentId);
        if (it == m_workflows.end()) {
            return {CancelStatus::AgentNotFound};
        }
        workflow = it->second.workflow;
    }
    return workflow->cancel();
}

AgentEngineSubscription AgentEngine::subscribe(AgentEngineEventHandler handler) {
    // Store as shared_ptr so the unsubscribe closure can erase by identity
    // (std::function is not equality-comparable).
    auto token = std::make_shared<AgentEngineEventHandler>(std::move(handler));
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_stopped) {
            m_subscribers.push_back(token);
        }
        // If m_stopped, the token is never registered: the returned
        // unsubscribe is a no-op and the handler will never fire.
    }
    return AgentEngineSubscription{
        [this, token]() {
            std::lock_guard<std::mutex> lock(m_mutex);
            // Erase the token by identity. After stop() clears m_subscribers,
            // the token is no longer in the vector, so this is a no-op.
            for (auto it = m_subscribers.begin(); it != m_subscribers.end(); ++it) {
                if (it->get() == token.get()) {
                    m_subscribers.erase(it);
                    break;
                }
            }
        }};
}

void AgentEngine::bindSubagentExecutorToAgent_(const AgentId& id,
                                                         AgentWorkflow& workflow,
                                                         const AgentConfig& config) {
    // Build a EngineSubagentExecutor backed by this manager's ControlBlock
    // (so children run through THIS manager), the agent's config as the
    // child config template, and the configured maxAgentDepth.
    auto executor = std::make_shared<EngineSubagentExecutor>(
        m_controlBlock, id, config, config.maxAgentDepth);
    workflow.bindSubagentExecutor(executor);

    // Task 12: ALSO bind the executor directly onto the AgentTool that was
    // registered by registerDefaultTools (with nullptr) in the factory. The
    // AgentTool stores the executor at registration time (Task 1), so a null
    // executor was baked in. Retrieve the Agent tool from the dependencies'
    // ToolManager and set the executor on it. The downcast is best-effort:
    // if the Agent tool was not registered (or is not an AgentTool), skip
    // silently — the child-delegation path is simply unavailable.
    auto& deps = workflow.dependencies();
    if (deps.tools != nullptr) {
        auto agentToolBase = deps.tools->getTool("Agent");
        if (agentToolBase != nullptr) {
            auto agentTool =
                std::dynamic_pointer_cast<agent_engine::AgentTool>(
                    agentToolBase);
            if (agentTool != nullptr) {
                agentTool->setSubagentExecutor(executor);
            }
        }
    }
}

void AgentEngine::emitEvent(const AgentId& id, AgentEvent event) noexcept {
    // A single drainer delivers the FIFO. Re-entrant and concurrent emitters
    // only append, so handlers are never invoked recursively and each event is
    // fully delivered before the next one begins.
    try {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_eventQueue.push_back(AgentEngineEvent{id, std::move(event)});
        if (m_dispatchingEvents) {
            return;
        }
        m_dispatchingEvents = true;
    } catch (...) {
        return;
    }

    for (;;) {
        AgentEngineEvent next;
        std::vector<std::shared_ptr<AgentEngineEventHandler>> snapshot;
        try {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_eventQueue.empty()) {
                m_dispatchingEvents = false;
                return;
            }
            next = std::move(m_eventQueue.front());
            m_eventQueue.pop_front();
            snapshot = m_subscribers;
        } catch (...) {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_dispatchingEvents = false;
            return;
        }

        for (const auto& handler : snapshot) {
            try {
                (*handler)(next);
            } catch (...) {
                // A subscriber is an observation boundary. One failing
                // observer must not break execution or suppress later ones.
            }
        }
    }
}

void AgentEngine::stop() noexcept {
    // Step 1: flip m_stopped and move the workflow map + subscribers out
    // under the lock so concurrent callers see Stopped immediately.
    std::unordered_map<AgentId, AgentEntry> localWorkflows;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_stopped) {
            return;
        }
        m_stopped = true;
        // Flip the control block's atomic flag so any AgentTool call waiting
        // on a child unblocks and returns "manager stopped" promptly (before
        // the workflow joins below, which would otherwise keep the child
        // agent's worker alive).
        m_controlBlock->stopped.store(true, std::memory_order_release);
        localWorkflows = std::move(m_workflows);
        m_workflows.clear();
    }

    // Step 2: stop all workflows CONCURRENTLY. Each task cancels the active
    // turn (no-op if idle), stops the workflow, and releases the
    // subscription handle (by moving the entry into the task and letting it
    // destruct). We wait on all futures before returning so the destructor
    // observes a fully-drained state.
    std::vector<std::future<void>> futures;
    futures.reserve(localWorkflows.size());
    for (auto& [id, entry] : localWorkflows) {
        AgentId currentId = id;
        futures.push_back(std::async(std::launch::async,
            [this, currentId](AgentEntry e) {
                e.workflow->stop();
                emitEvent(
                    currentId,
                    AgentEvent{AgentDestroyed{
                        AgentDestroyReason::EngineStopped}});
                e.subscription.unsubscribe();
            }, std::move(entry)));
    }
    // The map entries have been moved-from; clear the now-empty map.
    localWorkflows.clear();

    // Wait on every task. get() rethrows exceptions, but stop() is noexcept;
    // swallow any exception so destruction never throws.
    for (auto& f : futures) {
        try {
            f.get();
        } catch (...) {
            // Swallow: stop() must remain noexcept.
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_subscribers.clear();
    }
}

}  // namespace agent_engine
