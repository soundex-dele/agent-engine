// ============================================================================
// graphflow_agent_engine_api_smoke
// ============================================================================
//
// End-to-end smoke test for the agent_engine_api pimpl facade. Mirrors
// agent_engine_lifecycle_smoke.cpp but drives the full create -> submit ->
// (question -> resume)* -> drain-events -> destroy path through the public
// Api surface (no internal types) using a fake-provider config (no API key,
// no network).
//
// The default fake-provider script pauses the turn with an AskUserQuestion
// tool call, so the smoke answers it via resume() (same as the CLI smoke) and
// keeps draining until a terminal event arrives.
//
// Asserts:
//   - createAgent succeeds (ApiCreateStatus::Accepted)
//   - submit succeeds (ApiSubmitStatus::Accepted)
//   - the recorder receives >= 1 ApiEvent
//   - a terminal event (Completed / Failed) is observed within the deadline

#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

#include "agent_engine/api/agent_engine_api.h"

#ifndef GRAPHFLOW_SOURCE_DIR
#error "GRAPHFLOW_SOURCE_DIR must be defined"
#endif

namespace {

namespace api = agent_engine::api;

// Recorder subscribed to the engine. Events arrive on the engine worker
// thread, so the buffer + flags are guarded by a mutex and signalled via a
// condition variable. The main loop wakes on either a terminal event or a
// pending question (so it can resume()).
struct Recorder {
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<api::ApiEvent> events;
    bool terminal = false;
    bool hasQuestion = false;
    api::ApiQuestion pendingQuestion;

    void onEvent(const api::ApiEvent& ev) {
        bool signal = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            events.push_back(ev);
            if (ev.type == api::ApiEventType::Completed ||
                ev.type == api::ApiEventType::Failed) {
                terminal = true;
                signal = true;
            } else if (ev.type == api::ApiEventType::Question) {
                hasQuestion = true;
                pendingQuestion = ev.question;
                signal = true;
            }
        }
        if (signal) cv.notify_all();
    }
};

// Build a fake-provider config JSON (snake_case, as parsed by
// AgentConfig::fromJson). The workflow config file path is resolved against
// the repo source root so the test runs from any working directory.
std::string fakeConfigJson() {
    const std::string src = GRAPHFLOW_SOURCE_DIR;
    const std::string workflowPath =
        src + "/examples/agent_workflow.json";
    return R"({
        "fake_provider": true,
        "llm": { "provider": "fake", "model": "fake" },
        "tools": { "permissions": false, "max_concurrent": 10, "timeout_ms": 120000, "total_timeout_ms": 300000 },
        "system_instruction": "You are a test assistant.",
        "workflow": { "config_file": ")" +
        workflowPath + R"(" }
    })";
}

int fail(const std::string& msg) {
    std::cerr << "SMOKE FAIL: " << msg << "\n";
    return 1;
}

// Auto-answer a Question event with its first option (mirrors the CLI smoke,
// which picks option 1). Falls back to a plain-text "ok" if there are no
// structured options.
api::ApiUserAnswer answerFor(const api::ApiQuestion& q) {
    api::ApiUserAnswer ans;
    if (!q.options.empty()) {
        const auto& opt = q.options.front();
        ans.text = opt.label.empty() ? opt.value : opt.label;
        ans.selectedValues = {opt.value.empty() ? opt.label : opt.value};
    } else {
        ans.text = "ok";
    }
    return ans;
}

}  // namespace

int main() {
    api::AgentEngineApi engine;

    api::ApiToolDefinition tool;
    tool.name = "PythonEcho";
    tool.description = "Echo a JSON object";
    tool.inputSchema = R"({"type":"object"})";
    const auto registered = engine.registerTool(
        tool, [](const std::string& input, const api::ApiToolContext&) {
            api::ApiToolResult result;
            result.resultJson = input;
            return result;
        });
    if (registered.status != api::ApiRegisterToolStatus::Accepted) {
        return fail("registerTool failed: " + registered.errorMessage);
    }

    Recorder rec;
    auto subscription = engine.subscribe(
        [&rec](const api::ApiEvent& ev) { rec.onEvent(ev); });

    // --- createAgent ---
    const auto create = engine.createAgent(fakeConfigJson(), api::Credentials{});
    if (create.status != api::ApiCreateStatus::Accepted) {
        return fail("createAgent status=" + std::to_string((int)create.status) +
                    " err=" + create.errorMessage);
    }
    const std::string agentId = create.agentId;
    const auto lateRegistration = engine.registerTool(tool, {});
    if (lateRegistration.status !=
        api::ApiRegisterToolStatus::RegistrationClosed) {
        engine.destroyAgent(agentId);
        return fail("late registerTool was not rejected");
    }

    // --- submit ---
    const auto submit =
        engine.submit(agentId, api::ApiUserRequest{"Hello from the API smoke test."});
    if (submit.status != api::ApiSubmitStatus::Accepted) {
        engine.destroyAgent(agentId);
        return fail("submit status=" + std::to_string((int)submit.status) +
                    " err=" + submit.errorMessage);
    }

    // --- drain events; answer any mid-turn question via resume() ---
    bool terminalSeen = false;
    while (true) {
        std::unique_lock<std::mutex> lock(rec.mutex);
        const bool woke = rec.cv.wait_for(
            lock, std::chrono::seconds(30),
            [&] { return rec.terminal || rec.hasQuestion; });

        if (rec.terminal) {
            terminalSeen = true;
            break;
        }
        if (rec.hasQuestion) {
            const api::ApiQuestion q = rec.pendingQuestion;
            rec.hasQuestion = false;
            lock.unlock();
            engine.resume(agentId, answerFor(q));
            continue;
        }
        // Spurious wake with neither flag set: keep waiting unless we timed out.
        if (!woke) {
            engine.destroyAgent(agentId);
            return fail("timed out waiting for a terminal event");
        }
    }

    size_t received = 0;
    {
        std::lock_guard<std::mutex> lock(rec.mutex);
        received = rec.events.size();
    }

    // --- teardown ---
    engine.destroyAgent(agentId);
    subscription.unsubscribe();
    engine.stop();

    if (received < 1) {
        return fail("expected >= 1 event, received 0");
    }
    if (!terminalSeen) {
        return fail("no terminal (Completed/Failed) event observed");
    }

    std::cout << "SMOKE OK: agentId=" << agentId << " events=" << received << "\n";
    return 0;
}
