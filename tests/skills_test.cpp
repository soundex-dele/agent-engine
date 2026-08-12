// Regression coverage for the skills subsystem.
//
// Mirrors ProductionAgentFactory::create(): initBundledSkills() populates the
// process-global BundledSkillRegistry, then SkillsManager::loadBundledSkills()
// copies it into a per-agent manager, and loadFromDirectory() reads SKILL.md
// files from ~/.graphflow/skills. These previously left skills inert:
//   - initBundledSkills() was never called, and
//   - per-file static registrars were stripped by the linker because
//     agent_engine is a static library.

#include <cstdlib>
#include <string>
#include <unordered_set>
#include <vector>

#include <gtest/gtest.h>

#include "agent_engine/skills/bundled_skills.h"
#include "agent_engine/skills/skills_manager.h"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>

#include "agent_engine/agent_engine.h"
#include "agent_engine/agent_workflow.h"
#include "agent_engine/composition/agent_runtime_dependencies.h"
#include "agent_engine/composition/default_tool_wiring.h"
#include "agent_engine/core/types.h"
#include "agent_engine/llm/llm_manager.h"
#include "agent_engine/llm/llm_provider.h"
#include "agent_engine/tools/permission_manager.h"
#include "agent_engine/tools/tool_manager.h"
#include "agent_engine/tools/tool_orchestrator.h"

namespace {

std::unordered_set<std::string> to_set(const std::vector<std::string>& v) {
    return {v.begin(), v.end()};
}

}  // namespace

// Per-test SetUp calls initBundledSkills() exactly as the factory does. It is
// std::call_once-guarded, so repeated calls across tests are cheap no-ops.
class SkillsTest : public ::testing::Test {
  protected:
    void SetUp() override { agent_engine::initBundledSkills(); }
};

// initBundledSkills() registers the compiled-in skills into the registry. The
// factory relies on this; static self-registration does NOT work because
// agent_engine is a static library and the linker strips unreferenced TUs.
TEST_F(SkillsTest, InitPopulatesBundledRegistry) {
    const auto& skills = agent_engine::BundledSkillRegistry::instance().getSkills();
    EXPECT_NE(skills.find("debug"), skills.end());
    EXPECT_NE(skills.find("verify"), skills.end());
}

// loadBundledSkills() transfers the registry's skills into a SkillsManager.
// Before the factory fix this read an empty registry, so SkillTool always
// returned "skill not found".
TEST_F(SkillsTest, LoadBundledPopulatesManager) {
    agent_engine::SkillsManager mgr;
    ASSERT_EQ(mgr.size(), 0u);

    mgr.loadBundledSkills();

    EXPECT_EQ(mgr.size(), 2u);
    const auto names = to_set(mgr.listSkillNames());
    EXPECT_TRUE(names.count("debug"));
    EXPECT_TRUE(names.count("verify"));
    EXPECT_TRUE(mgr.hasSkill("debug"));
    EXPECT_TRUE(mgr.hasSkill("verify"));
}

// getSkill() returns parsed content so SkillTool can hand it to the LLM.
TEST_F(SkillsTest, BundledSkillHasContent) {
    agent_engine::SkillsManager mgr;
    mgr.loadBundledSkills();

    const auto verify = mgr.getSkill("verify");
    ASSERT_NE(verify, nullptr);
    EXPECT_FALSE(verify->content.empty());
    EXPECT_EQ(verify->source, agent_engine::SkillInfo::Source::BUNDLED);
    EXPECT_TRUE(verify->user_invocable);
}

// Filesystem loading from the engine's default ~/.graphflow/skills directory.
// Skipped when the directory is absent (e.g. on CI) so the suite stays green
// anywhere; on a machine with the sample skill it confirms end-to-end parsing.
TEST_F(SkillsTest, LoadsFromFilesystemDefaultDir) {
    const char* home = std::getenv("USERPROFILE");
    if (home == nullptr || home[0] == '\0') {
        home = std::getenv("HOME");
    }
    if (home == nullptr || home[0] == '\0') {
        GTEST_SKIP() << "no HOME/USERPROFILE set";
    }

    const std::string dir = std::string(home) + "/.graphflow/skills";
    agent_engine::SkillsManager mgr;
    const size_t loaded = mgr.loadFromDirectory(dir);
    if (loaded == 0u) {
        GTEST_SKIP() << "no skills found in " << dir;
    }

    EXPECT_GE(loaded, 1u);
    for (const auto& name : mgr.listSkillNames()) {
        const auto info = mgr.getSkill(name);
        ASSERT_NE(info, nullptr);
        EXPECT_FALSE(info->content.empty());
        EXPECT_EQ(info->source, agent_engine::SkillInfo::Source::FILESYSTEM);
    }
}

// ============================================================================
// End-to-end: the assembled system prompt must include the [skills] section
// when skills are loaded but NO explicit directory is configured — the GUI's
// default scenario (skills_directory=""). Before the discovery-node fix, an
// empty directory skipped the manager->discoveredSkills seeding, so the
// [skills] section was silently omitted even though skills were loaded.
// ============================================================================
namespace agent_engine {
namespace {

// A provider that records the assembled system prompt it receives and returns a
// clean final text response (no tool calls), so the turn completes in one LLM
// step. chatWithContext/chatWithSystemBlocksAndContext both delegate to chat(),
// so this capture sees the prompt regardless of the caching path.
class CapturingProvider : public LLMProvider {
public:
    CapturingProvider(std::shared_ptr<std::string> captured,
                      std::shared_ptr<std::vector<Message>> capturedMessages)
        : m_captured(std::move(captured)),
          m_capturedMessages(std::move(capturedMessages)) {}

    Response chat(const std::vector<Message>& messages,
                  const std::string& system,
                  const std::vector<ToolDefinition>& /*tools*/) override {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            *m_captured = system;
            *m_capturedMessages = messages;
        }
        Response r;
        r.model = "capture-model";
        r.success = true;
        r.content = "ok";
        r.finish_reason = "stop";
        return r;
    }

    Response chatStream(const std::vector<Message>& messages,
                        StreamCallback callback,
                        const std::string& system,
                        const std::vector<ToolDefinition>& tools) override {
        const auto r = chat(messages, system, tools);
        if (callback && r.success) {
            StreamChunk chunk;
            chunk.content = r.content;
            chunk.model = r.model;
            callback(chunk);
            StreamChunk done;
            done.is_done = true;
            done.finish_reason = r.finish_reason;
            callback(done);
        }
        return r;
    }

    std::string getName() const override { return "capture"; }
    std::string getDefaultModel() const override { return "capture-model"; }
    bool healthCheck() override { return true; }

private:
    std::shared_ptr<std::string> m_captured;
    std::shared_ptr<std::vector<Message>> m_capturedMessages;
    std::mutex m_mutex;
};

// Mirrors ProductionAgentFactory: loads bundled skills exactly as production
// (initBundledSkills + loadBundledSkills) with the directory LEFT EMPTY, and
// registers the capturing provider so the test can inspect the prompt.
class SkillsPromptFactory : public IAgentFactory {
public:
    SkillsPromptFactory(
        std::shared_ptr<std::string> captured,
        std::shared_ptr<std::vector<Message>> capturedMessages =
            std::make_shared<std::vector<Message>>())
        : m_captured(std::move(captured)),
          m_capturedMessages(std::move(capturedMessages)) {}

    std::shared_ptr<AgentWorkflow> create(const AgentConfig& config) override {
        auto llm = std::make_shared<LLMManager>();
        llm->registerProvider("fake",
            std::make_unique<CapturingProvider>(m_captured, m_capturedMessages));
        llm->setDefaultProvider("fake");

        auto skills = std::make_shared<SkillsManager>();
        // Production path: populate the registry, then load into the manager.
        // directory is intentionally empty (the GUI default).
        initBundledSkills();
        skills->loadBundledSkills();

        auto permissions = std::make_shared<PermissionManager>();
        permissions->setBypassMode(true);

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
    std::shared_ptr<std::string> m_captured;
    std::shared_ptr<std::vector<Message>> m_capturedMessages;
};

AgentConfig skillsPromptConfig() {
    AgentConfig config;
    config.llm.provider = "fake";
    config.llm.streaming = false;
    config.tools.permissions = false;  // bypass
    // skills.directory intentionally empty; skills.enabled / dynamicLoading
    // default to true.
    config.workflowConfigFile =
        std::string(GRAPHFLOW_SOURCE_DIR) +
        "/examples/agent_workflow.json";
    return config;
}

}  // namespace

TEST(SkillsEndToEnd, AssembledSystemPromptIncludesSkillsSection) {
    const auto captured = std::make_shared<std::string>();

    AgentEngine engine(std::make_shared<SkillsPromptFactory>(captured));
    std::mutex mutex;
    std::condition_variable cv;
    bool terminal = false;

    auto subscription = engine.subscribe([&](const AgentEngineEvent& event) {
        if (std::holds_alternative<RequestCompleted>(event.event) ||
            std::holds_alternative<RequestFailed>(event.event)) {
            std::lock_guard<std::mutex> lock(mutex);
            terminal = true;
            cv.notify_all();
        }
    });

    const AgentId id = engine.createAgent(skillsPromptConfig());
    ASSERT_EQ(engine.submit(id, UserRequest{"hi"}).status, SubmitStatus::Accepted);

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(10),
                                [&] { return terminal; }))
            << "turn did not reach a terminal event";
    }

    engine.destroyAgent(id);
    subscription.unsubscribe();

    ASSERT_FALSE(captured->empty()) << "provider never received a system prompt";
    EXPECT_NE(captured->find("[skills]"), std::string::npos)
        << "system prompt missing the [skills] section";
    EXPECT_NE(captured->find("verify"), std::string::npos);
    EXPECT_NE(captured->find("debug"), std::string::npos);
}

TEST(SkillsEndToEnd, QueryPreloadInjectsSkillAndOverridesSystemPrompt) {
    const auto capturedPrompt = std::make_shared<std::string>();
    const auto capturedMessages = std::make_shared<std::vector<Message>>();
    AgentEngine engine(std::make_shared<SkillsPromptFactory>(
        capturedPrompt, capturedMessages));
    std::mutex mutex;
    std::condition_variable cv;
    bool terminal = false;
    bool skillProgress = false;

    auto subscription = engine.subscribe([&](const AgentEngineEvent& event) {
        if (const auto* progress = std::get_if<RequestProgress>(&event.event)) {
            if (progress->category == ProgressCategory::Skill &&
                progress->text.find("verify") != std::string::npos) {
                std::lock_guard<std::mutex> lock(mutex);
                skillProgress = true;
            }
        }
        if (std::holds_alternative<RequestCompleted>(event.event) ||
            std::holds_alternative<RequestFailed>(event.event)) {
            std::lock_guard<std::mutex> lock(mutex);
            terminal = true;
            cv.notify_all();
        }
    });

    const AgentId id = engine.createAgent(skillsPromptConfig());
    ASSERT_EQ(
        engine.submit(id, UserRequest{"hi", "updated system", {"verify"}}).status,
        SubmitStatus::Accepted);
    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(10),
                                [&] { return terminal; }));
    }

    engine.destroyAgent(id);
    subscription.unsubscribe();
    EXPECT_NE(capturedPrompt->find("updated system"), std::string::npos);
    ASSERT_GE(capturedMessages->size(), 3u);
    EXPECT_EQ((*capturedMessages)[0].role, MessageRole::USER);
    EXPECT_EQ((*capturedMessages)[1].role, MessageRole::ASSISTANT);
    EXPECT_EQ((*capturedMessages)[1].tool_name, "Skill");
    EXPECT_EQ((*capturedMessages)[2].role, MessageRole::TOOL);
    EXPECT_EQ((*capturedMessages)[2].tool_name, "Skill");
    EXPECT_NE((*capturedMessages)[2].content.find("# Skill: verify"),
              std::string::npos);
    EXPECT_TRUE(skillProgress);
}

TEST(SkillsEndToEnd, ConsecutiveQueriesSwitchSystemPromptInSameSession) {
    const auto capturedPrompt = std::make_shared<std::string>();
    AgentEngine engine(std::make_shared<SkillsPromptFactory>(capturedPrompt));
    std::mutex mutex;
    std::condition_variable cv;
    int completed = 0;
    auto subscription = engine.subscribe([&](const AgentEngineEvent& event) {
        if (std::holds_alternative<RequestCompleted>(event.event) ||
            std::holds_alternative<RequestFailed>(event.event)) {
            std::lock_guard<std::mutex> lock(mutex);
            ++completed;
            cv.notify_all();
        }
    });

    const AgentId id = engine.createAgent(skillsPromptConfig());
    ASSERT_EQ(engine.submit(id, UserRequest{"first", "agent A", {}}).status,
              SubmitStatus::Accepted);
    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(10),
                                [&] { return completed == 1; }));
    }
    EXPECT_NE(capturedPrompt->find("agent A"), std::string::npos);

    ASSERT_EQ(engine.submit(id, UserRequest{"second", "agent B", {}}).status,
              SubmitStatus::Accepted);
    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(10),
                                [&] { return completed == 2; }));
    }
    EXPECT_NE(capturedPrompt->find("agent B"), std::string::npos);
    EXPECT_EQ(capturedPrompt->find("agent A"), std::string::npos);

    engine.destroyAgent(id);
    subscription.unsubscribe();
}

}  // namespace agent_engine
