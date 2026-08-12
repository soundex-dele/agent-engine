#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include "agent_engine/agent_engine.h"

#ifndef GRAPHFLOW_SOURCE_DIR
#error "GRAPHFLOW_SOURCE_DIR must be defined"
#endif

namespace {

agent_engine::AgentConfig fakeConfig() {
    agent_engine::AgentConfig config;
    config.fakeProvider = true;
    config.llm.provider = "fake";
    config.workflowConfigFile =
        std::string(GRAPHFLOW_SOURCE_DIR) +
        "/examples/agent_workflow.json";
    return config;
}

}  // namespace

int main() {
    using namespace agent_engine;

    AgentEngine engine(std::make_shared<ProductionAgentFactory>());
    std::vector<AgentEngineEvent> events;
    auto throwing = engine.subscribe(
        [](const AgentEngineEvent&) { throw std::runtime_error("observer"); });
    auto recording = engine.subscribe(
        [&](const AgentEngineEvent& event) { events.push_back(event); });

    const AgentId first = engine.createAgent(fakeConfig());
    const AgentId second = engine.createAgent(fakeConfig());

    if (engine.destroyAgent(first).status != DestroyStatus::Accepted ||
        engine.destroyAgent(first).status != DestroyStatus::AgentNotFound) {
        return 1;
    }
    engine.stop();

    auto count = [&](const AgentId& id, bool destroyed) {
        return std::count_if(
            events.begin(), events.end(),
            [&](const AgentEngineEvent& event) {
                if (event.agentId != id) {
                    return false;
                }
                return destroyed
                    ? std::holds_alternative<AgentDestroyed>(event.event)
                    : std::holds_alternative<AgentCreated>(event.event);
            });
    };

    if (count(first, false) != 1 || count(first, true) != 1 ||
        count(second, false) != 1 || count(second, true) != 1) {
        return 2;
    }

    const auto firstDestroyed = std::find_if(
        events.begin(), events.end(),
        [&](const AgentEngineEvent& event) {
            return event.agentId == first &&
                std::holds_alternative<AgentDestroyed>(event.event);
        });
    const auto secondDestroyed = std::find_if(
        events.begin(), events.end(),
        [&](const AgentEngineEvent& event) {
            return event.agentId == second &&
                std::holds_alternative<AgentDestroyed>(event.event);
        });
    if (firstDestroyed == events.end() || secondDestroyed == events.end() ||
        std::get<AgentDestroyed>(firstDestroyed->event).reason !=
            AgentDestroyReason::Explicit ||
        std::get<AgentDestroyed>(secondDestroyed->event).reason !=
            AgentDestroyReason::EngineStopped) {
        return 3;
    }

    throwing.unsubscribe();
    recording.unsubscribe();
    return 0;
}
