// Regression test for the subagent recursion-depth guard (B1).
//
// Before the fix, SubagentRequest::depth was always 0, the parent-derived
// depth fields were dead, and EngineSubagentExecutor::start's
// `request.depth >= m_maxDepth` guard could never trip — so a model that
// invokes the Agent tool could recurse without limit. After the fix the
// executor derives the parent agent's authoritative depth from the manager
// and rejects a child when parentDepth + 1 >= maxAgentDepth.
//
// This test drives the real Agent-tool chain with a scripted provider that
// emits exactly one Agent tool-call globally; with maxAgentDepth = 0 the guard
// must reject the spawn so only the top-level agent is ever created.

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <variant>
#include <vector>

#include "agent_engine/agent_engine.h"
#include "agent_engine/agent_workflow.h"
#include "agent_engine/composition/agent_runtime_dependencies.h"
#include "agent_engine/composition/default_tool_wiring.h"
#include "agent_engine/core/types.h"
#include "agent_engine/llm/llm_manager.h"
#include "agent_engine/llm/llm_provider.h"
#include "agent_engine/skills/skills_manager.h"
#include "agent_engine/tools/agent_tool.h"
#include "agent_engine/tools/permission_manager.h"
#include "agent_engine/tools/tool_manager.h"
#include "agent_engine/tools/tool_orchestrator.h"

namespace agent_engine {
namespace {

// A provider that, across the whole process, emits exactly one Agent tool-call
// (on the first chat() invocation) and a final text response thereafter. The
// decision is global via a shared atomic, so even if the depth guard were
// broken and a child were created, that child would receive a final response
// (not another Agent call) — keeping the test bounded rather than recursing.
class OnceAgentCallProvider : public LLMProvider {
public:
    explicit OnceAgentCallProvider(std::shared_ptr<std::atomic<int>> calls)
        : m_calls(std::move(calls)) {}

    LLMProvider::Response chat(const std::vector<Message>& /*messages*/,
                               const std::string& /*system*/,
                               const std::vector<ToolDefinition>& /*tools*/) override {
        return nextResponse();
    }

    LLMProvider::Response chatStream(const std::vector<Message>& messages,
                                     StreamCallback callback,
                                     const std::string& system,
                                     const std::vector<ToolDefinition>& tools) override {
        (void)messages;
        (void)system;
        (void)tools;
        auto response = nextResponse();
        if (callback && response.success && response.tool_calls.empty()) {
            StreamChunk chunk;
            chunk.content = response.content;
            chunk.model = response.model;
            callback(chunk);
            StreamChunk done;
            done.is_done = true;
            done.finish_reason = response.finish_reason;
            callback(done);
        }
        return response;
    }

    std::string getName() const override { return "once-agent"; }
    std::string getDefaultModel() const override { return "once-agent-model"; }
    bool healthCheck() override { return true; }

private:
    LLMProvider::Response nextResponse() {
        LLMProvider::Response r;
        r.model = "once-agent-model";
        r.success = true;
        if (m_calls->fetch_add(1) == 0) {
            ToolCall tc;
            tc.tool_name = "Agent";
            tc.tool_input = R"({"subagent_type":"depth-test-worker",)"
                            R"("description":"spawn a child","prompt":"run"})";
            tc.tool_call_id = "call_depth_1";
            r.tool_calls.push_back(std::move(tc));
            r.finish_reason = "tool_calls";
        } else {
            r.content = "final";
            r.finish_reason = "stop";
        }
        return r;
    }

    std::shared_ptr<std::atomic<int>> m_calls;
};

// Factory mirroring ProductionAgentFactory (agent_engine.cpp) but registering a
// fresh OnceAgentCallProvider per agent, all sharing one atomic so the Agent
// tool-call fires at most once globally. Tools/orchestrator/permissions are
// wired exactly as production so the Agent tool + its executor binding (applied
// by the manager in createAgent_) are exercised.
class DepthTestFactory : public IAgentFactory {
public:
    DepthTestFactory() : m_calls(std::make_shared<std::atomic<int>>(0)) {}

    std::shared_ptr<AgentWorkflow> create(const AgentConfig& config) override {
        auto llm = std::make_shared<LLMManager>();
        llm->registerProvider("fake",
            std::make_unique<OnceAgentCallProvider>(m_calls));
        llm->setDefaultProvider("fake");

        auto skills = std::make_shared<SkillsManager>();
        auto permissions = std::make_shared<PermissionManager>();
        permissions->setBypassMode(true);  // no interactive permission prompts

        auto tools = std::make_shared<ToolManager>(permissions);
        registerDefaultTools(*tools, skills, /*subagent_executor=*/nullptr);

        ToolOrchestrator::Config orchConfig;
        orchConfig.max_concurrent = 1;
        orchConfig.timeout = std::chrono::milliseconds(60000);
        orchConfig.total_timeout = std::chrono::milliseconds(300000);
        auto orchestrator = std::make_shared<ToolOrchestrator>(tools, orchConfig);

        auto workflow = std::make_shared<AgentWorkflow>(config);
        AgentRuntimeDependencies deps;
        deps.llm = llm;
        deps.skills = skills;
        deps.permissions = permissions;
        deps.tools = tools;
        deps.orchestrator = orchestrator;
        workflow->bindDependencies(std::move(deps));
        return workflow;
    }

private:
    std::shared_ptr<std::atomic<int>> m_calls;
};

AgentConfig depthConfig(int maxDepth) {
    AgentConfig config;
    config.llm.provider = "fake";
    config.llm.streaming = false;
    config.tools.permissions = false;  // bypass
    config.maxAgentDepth = maxDepth;
    config.workflowConfigFile =
        std::string(GRAPHFLOW_SOURCE_DIR) +
        "/examples/agent_workflow.json";
    return config;
}

TEST(SubagentDepthTest, GuardRejectsChildWhenMaxAgentDepthIsZero) {
    // Register a worker agent type so AgentTool::executeSync reaches the
    // executor. Without this it short-circuits with "type not found" before the
    // depth guard is ever consulted, which would mask the bug.
    AgentDefinition worker;
    worker.agent_type = "depth-test-worker";
    worker.name = "Depth Test Worker";
    worker.description = "worker";
    AgentTool::registerAgentType(worker);

    AgentEngine engine(std::make_shared<DepthTestFactory>());
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<AgentEngineEvent> events;
    bool terminal = false;

    auto subscription = engine.subscribe([&](const AgentEngineEvent& event) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            events.push_back(event);
        }
        if (std::holds_alternative<RequestCompleted>(event.event) ||
            std::holds_alternative<RequestFailed>(event.event)) {
            std::lock_guard<std::mutex> lock(mutex);
            terminal = true;
            cv.notify_all();
        }
    });

    const AgentId id = engine.createAgent(depthConfig(/*maxDepth=*/0));
    ASSERT_EQ(engine.submit(id, UserRequest{"spawn a child"}).status,
              SubmitStatus::Accepted);

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(10),
                                [&] { return terminal; }))
            << "top-level turn did not reach a terminal event";
    }

    // With maxAgentDepth = 0 the guard rejects the spawn (parentDepth 0 + 1 >=
    // 0), so only the top-level agent is ever created. A broken guard would
    // create at least one child -> AgentCreated count >= 2.
    int createdCount = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& ev : events) {
            if (std::holds_alternative<AgentCreated>(ev.event)) {
                ++createdCount;
            }
        }
    }
    EXPECT_EQ(createdCount, 1)
        << "depth guard failed to reject the spawn; a child agent was created";

    engine.destroyAgent(id);
    subscription.unsubscribe();
}

// Positive counterpart: with a generous maxAgentDepth the spawn is allowed and
// exactly one child is created + run through EngineSubagentExecutor. Previously
// DISABLED_ because this path std::terminate'd: the child destroyed itself on
// its own worker thread during its terminal-event callback (destroying a still-
// joinable SerialExecutor worker). Fixed by deferring cleanup off the child
// worker onto the consumer thread (wait()/destruction). Runs the real create +
// submit + wait + tear-down chain with a scripted provider so the child
// receives the final response and does not recurse (the Agent tool-call is
// emitted only once globally).
TEST(SubagentDepthTest, GuardAllowsChildWhenMaxAgentDepthIsLarge) {
    // Sanity counterpart: with a generous maxAgentDepth the spawn is allowed and
    // exactly one child is created (the child receives the final response and
    // does not recurse, because the Agent tool-call is emitted only once
    // globally).
    AgentDefinition worker;
    worker.agent_type = "depth-test-worker";
    worker.name = "Depth Test Worker";
    worker.description = "worker";
    AgentTool::registerAgentType(worker);

    AgentEngine engine(std::make_shared<DepthTestFactory>());
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<AgentEngineEvent> events;
    int completedTopLevel = 0;
    AgentId topLevelId;

    auto subscription = engine.subscribe([&](const AgentEngineEvent& event) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            events.push_back(event);
        }
        // The top-level turn completes only after the child returns. Wait for
        // the top-level's own terminal event.
        if (event.agentId == topLevelId &&
            (std::holds_alternative<RequestCompleted>(event.event) ||
             std::holds_alternative<RequestFailed>(event.event))) {
            std::lock_guard<std::mutex> lock(mutex);
            ++completedTopLevel;
            cv.notify_all();
        }
    });

    topLevelId = engine.createAgent(depthConfig(/*maxDepth=*/5));
    ASSERT_EQ(engine.submit(topLevelId, UserRequest{"spawn a child"}).status,
              SubmitStatus::Accepted);

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(15),
                                [&] { return completedTopLevel > 0; }))
            << "top-level turn did not reach a terminal event";
    }

    int createdCount = 0;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& ev : events) {
            if (std::holds_alternative<AgentCreated>(ev.event)) {
                ++createdCount;
            }
        }
    }
    EXPECT_EQ(createdCount, 2);  // top-level + exactly one child

    engine.destroyAgent(topLevelId);
    subscription.unsubscribe();
}

}  // namespace
}  // namespace agent_engine
