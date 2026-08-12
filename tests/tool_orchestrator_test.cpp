#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include "agent_engine/tools/permission_manager.h"
#include "agent_engine/tools/tool_manager.h"
#include "agent_engine/tools/tool_orchestrator.h"

namespace agent_engine {
namespace {

class BoundedProbeTool final : public Tool {
public:
    BoundedProbeTool(std::atomic<int>& active, std::atomic<int>& peak)
        : active_(active), peak_(peak) {}

    Info getInfo() const override {
        return Info{"probe", "bounded concurrency probe",
                    R"({"type":"object"})", PermissionLevel::SAFE, false};
    }

    Future<ToolResult> execute(const std::string& input) override {
        const int current = active_.fetch_add(1) + 1;
        int observed = peak_.load();
        while (current > observed &&
               !peak_.compare_exchange_weak(observed, current)) {}
        const int delay = nlohmann::json::parse(input).value("delay", 20);
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        active_.fetch_sub(1);

        ToolResult result;
        result.success = true;
        result.result = input;
        Future<ToolResult> future;
        future.set(std::move(result));
        return future;
    }

    bool isConcurrencySafe() const override { return true; }

private:
    std::atomic<int>& active_;
    std::atomic<int>& peak_;
};

TEST(ToolOrchestratorTest, EnforcesMaxConcurrentAndReportsCompletionOrder) {
    auto permissions = std::make_shared<PermissionManager>();
    permissions->setBypassMode(true);
    auto tools = std::make_shared<ToolManager>(permissions);
    std::atomic<int> active{0};
    std::atomic<int> peak{0};
    tools->registerTool("probe", std::make_unique<BoundedProbeTool>(active, peak));

    ToolOrchestrator::Config config;
    config.max_concurrent = 2;
    config.timeout = std::chrono::seconds(2);
    config.total_timeout = std::chrono::seconds(5);
    ToolOrchestrator orchestrator(tools, config);

    std::vector<ToolExecutionRequest> requests;
    requests.emplace_back("slow", "probe", R"({"delay":80})", "q");
    requests.emplace_back("fast", "probe", R"({"delay":10})", "q");
    requests.emplace_back("last", "probe", R"({"delay":10})", "q");
    std::vector<std::string> completed;
    std::mutex completedMutex;
    ToolOrchestrator::Callbacks callbacks;
    callbacks.on_complete = [&](const ToolExecutionResult& result) {
        std::lock_guard<std::mutex> lock(completedMutex);
        completed.push_back(result.tool_use_id);
    };

    EXPECT_TRUE(orchestrator.execute(requests, callbacks));
    EXPECT_LE(peak.load(), 2);
    EXPECT_EQ(peak.load(), 2);
    ASSERT_EQ(completed.size(), 3u);
    EXPECT_EQ(completed.front(), "fast");
}

}  // namespace
}  // namespace agent_engine
