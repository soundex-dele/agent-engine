#include <memory>

#include "agent_engine/agent_engine.h"

int main() {
    auto factory = std::make_shared<agent_engine::ProductionAgentFactory>();
    agent_engine::AgentEngine engine(factory);
    agent_engine::AgentConfig config;
    (void)engine;
    (void)config;
    return 0;
}
