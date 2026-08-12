#include <gtest/gtest.h>

#include <algorithm>
#include <condition_variable>
#include <chrono>
#include <atomic>
#include <thread>
#include <memory>
#include <mutex>
#include <variant>
#include <vector>

#include "agent_engine/agent_engine.h"
#include "agent_engine/tools/bash_tool.h"

namespace agent_engine {
namespace {

AgentConfig fakeConfig() {
    AgentConfig config;
    config.fakeProvider = true;
    config.llm.provider = "fake";
    config.workflowConfigFile =
        std::string(GRAPHFLOW_SOURCE_DIR) +
        "/examples/agent_workflow.json";
    return config;
}

TEST(AgentEngineLifecycleTest, EmitsCreatedAndDestroyedExactlyOnce) {
    AgentEngine engine(std::make_shared<ProductionAgentFactory>());
    std::mutex mutex;
    std::vector<AgentEngineEvent> events;
    auto subscription = engine.subscribe([&](const AgentEngineEvent& event) {
        std::lock_guard<std::mutex> lock(mutex);
        events.push_back(event);
    });

    const AgentId id = engine.createAgent(fakeConfig());
    EXPECT_EQ(engine.destroyAgent(id).status, DestroyStatus::Accepted);
    EXPECT_EQ(engine.destroyAgent(id).status, DestroyStatus::AgentNotFound);

    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].agentId, id);
    EXPECT_TRUE(std::holds_alternative<AgentCreated>(events[0].event));
    EXPECT_EQ(events[1].agentId, id);
    EXPECT_TRUE(std::holds_alternative<AgentDestroyed>(events[1].event));

    subscription.unsubscribe();
}

TEST(AgentEngineLifecycleTest, StopDestroysEveryAgentBeforeDroppingSubscribers) {
    AgentEngine engine(std::make_shared<ProductionAgentFactory>());
    std::vector<AgentEngineEvent> events;
    auto subscription = engine.subscribe(
        [&](const AgentEngineEvent& event) { events.push_back(event); });

    const AgentId first = engine.createAgent(fakeConfig());
    const AgentId second = engine.createAgent(fakeConfig());
    engine.stop();

    auto destroyedCount = [&](const AgentId& id) {
        return std::count_if(events.begin(), events.end(),
            [&](const AgentEngineEvent& event) {
                return event.agentId == id &&
                    std::holds_alternative<AgentDestroyed>(event.event);
            });
    };
    EXPECT_EQ(destroyedCount(first), 1);
    EXPECT_EQ(destroyedCount(second), 1);

    subscription.unsubscribe();
}

TEST(AgentEngineLifecycleTest,
     ReentrantRepeatedCancelIsOrderedAndHasSingleCancellationEvent) {
    AgentEngine engine(std::make_shared<ProductionAgentFactory>());
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<AgentEngineEvent> events;
    AgentId id;

    auto subscription = engine.subscribe([&](const AgentEngineEvent& event) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            events.push_back(event);
        }
        if (event.agentId == id &&
            std::holds_alternative<RequestStarted>(event.event)) {
            EXPECT_EQ(engine.cancel(id).status, CancelStatus::Accepted);
            EXPECT_EQ(engine.cancel(id).status, CancelStatus::Accepted);
        }
        if (event.agentId == id &&
            std::holds_alternative<RequestCancelled>(event.event)) {
            cv.notify_all();
        }
    });

    id = engine.createAgent(fakeConfig());
    ASSERT_EQ(engine.submit(id, UserRequest{"cancel me"}).status,
              SubmitStatus::Accepted);

    {
        std::unique_lock<std::mutex> lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, std::chrono::seconds(5), [&] {
            return std::any_of(events.begin(), events.end(),
                [&](const AgentEngineEvent& event) {
                    return event.agentId == id &&
                        std::holds_alternative<RequestCancelled>(event.event);
                });
        }));
    }

    std::vector<AgentEvent> requestEvents;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& event : events) {
            if (event.agentId == id &&
                !std::holds_alternative<AgentCreated>(event.event)) {
                requestEvents.push_back(event.event);
            }
        }
    }
    ASSERT_GE(requestEvents.size(), 3u);
    EXPECT_TRUE(std::holds_alternative<RequestStarted>(requestEvents.front()));
    EXPECT_EQ(std::count_if(
        requestEvents.begin(), requestEvents.end(), [](const AgentEvent& event) {
            return std::holds_alternative<CancellationRequested>(event);
        }), 1);
    EXPECT_EQ(std::count_if(
        requestEvents.begin(), requestEvents.end(), [](const AgentEvent& event) {
            return std::holds_alternative<RequestCancelled>(event);
        }), 1);

    engine.destroyAgent(id);
    subscription.unsubscribe();
}

TEST(AgentExecutionGateTest, StopWhileCancellingStillOwnsStoppedTerminal) {
    AgentExecutionGate gate;
    const auto submit = gate.trySubmit();
    ASSERT_EQ(submit.result.status, SubmitStatus::Accepted);
    const auto firstCancel = gate.tryCancel();
    const auto repeatedCancel = gate.tryCancel();

    EXPECT_EQ(firstCancel.previousState, AgentExecutionState::Running);
    EXPECT_EQ(repeatedCancel.previousState, AgentExecutionState::Cancelling);

    const auto stop = gate.stopWithAdmission();
    EXPECT_TRUE(stop.activeTurn);
    const auto terminal = gate.consumeStoppedFailure(submit.generation);
    EXPECT_TRUE(terminal.accepted());
    EXPECT_EQ(terminal.cancellationCode, ErrorCode::Stopped);
}

#ifndef _WIN32
TEST(BashCancellationTest, TerminatesRunningProcessPromptly) {
    UnixExecutor executor;
    std::atomic<bool> cancel{false};
    std::string stdoutOutput;
    std::string stderrOutput;
    int exitCode = 0;
    bool timedOut = false;
    bool cancelled = false;
    std::thread canceller([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        cancel.store(true);
    });

    const auto started = std::chrono::steady_clock::now();
    EXPECT_TRUE(executor.execute(
        "sleep 5", 5000, stdoutOutput, stderrOutput, exitCode, timedOut,
        cancelled, [&] { return cancel.load(); }));
    const auto elapsed = std::chrono::steady_clock::now() - started;
    canceller.join();

    EXPECT_TRUE(cancelled);
    EXPECT_FALSE(timedOut);
    EXPECT_LT(elapsed, std::chrono::seconds(2));
}
#else
TEST(BashCancellationTest, TimedOutWorkerCanFinishAfterExecuteReturns) {
    WindowsExecutor executor;
    std::string stdoutOutput;
    std::string stderrOutput;
    int exitCode = 0;
    bool timedOut = false;
    bool cancelled = false;

    EXPECT_TRUE(executor.execute(
        "powershell -NoProfile -Command \"Start-Sleep -Milliseconds 100\"",
        1, stdoutOutput, stderrOutput, exitCode, timedOut, cancelled));
    EXPECT_TRUE(timedOut);
    EXPECT_FALSE(cancelled);

    // The executor deliberately detaches timed-out workers. Give this one
    // time to finish and exercise its post-_pclose shared-state update.
    std::this_thread::sleep_for(std::chrono::seconds(1));
}
#endif

}  // namespace
}  // namespace agent_engine
