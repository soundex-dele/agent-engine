/**
 * @file agent_workflow_test.cpp
 * @brief Interactive manager-based CLI for the agent workflow runtime.
 *
 * Loads a non-sensitive JSON config, creates a production AgentEngine,
 * subscribes to manager events, and runs an interactive terminal loop. The API
 * key is read ONLY from the OPENAI_API_KEY environment variable; it is never
 * persisted to disk and never logged.
 *
 * Usage:
 *   $env:OPENAI_API_KEY='<your-key>'
 *   build\examples\Debug\graphflow_agent_workflow_cli.exe \
 *       engine\agent_engine\examples\agent_workflow_config.json
 *
 * In the loop, type a message and press Enter to submit a turn. When the agent
 * asks a question (ask_user), pick an option by number. Type "exit" (or EOF)
 * to quit.
 */

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif
#include <nlohmann/json.hpp>

#include "agent_workflow_cli.h"
#include "agent_engine/agent_config.h"
#include "agent_engine/agent_engine.h"
#include "agent_engine/protocol/result.h"  // AgentWorkflowException
#include "agent_engine/runtime/agent_events.h"  // AgentId, AgentEngineEvent

int main(int argc, char** argv) {
    using namespace agent_engine;
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif

    utoolkit::logging::Logger::GetInstance().Initialize(
        "cli_test", "[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%l%$] [%t] %v",
        utoolkit::logging::LogLevel::Trace);

    // The config path is the only command-line argument. It points at a
    // non-sensitive JSON file (model, timeouts, system instruction). The API
    // key is NEVER in this file.
    std::string configPath = (argc > 1)
        ? argv[1]
        : "examples/agent_workflow_config.json";

    std::ifstream f(configPath);
    if (!f) {
        std::cerr << "failed to open config file: " << configPath << "\n";
        return 1;
    }

    nlohmann::json cfgJson;
    try {
        f >> cfgJson;
    } catch (const std::exception& e) {
        std::cerr << "failed to parse config JSON: " << e.what() << "\n";
        return 1;
    }

    const auto cfgResult = AgentConfig::fromJson(cfgJson);
    if (!cfgResult.ok()) {
        std::cerr << "invalid config: " << cfgResult.error().message << "\n";
        return 1;
    }

    // Production factory reads OPENAI_API_KEY from the environment inside
    // create(). We do NOT read or log the key here.
    auto factory = std::make_shared<ProductionAgentFactory>();
    auto manager = std::make_shared<AgentEngine>(factory);

    AgentId agentId;
    try {
        // Throws AgentWorkflowException (ErrorCode::MissingApiKey) when
        // OPENAI_API_KEY is unset/empty.
        agentId = manager->createAgent(cfgResult.value());
    } catch (const AgentWorkflowException& e) {
        std::cerr << "failed to create agent: " << e.what() << "\n";
        std::cerr << "Hint: set the OPENAI_API_KEY environment variable.\n";
        return 1;
    }

    std::cout << "Agent created (id: " << agentId << ").\n"
              << "Workflow graph: " << cfgResult.value().workflowConfigFile
              << "\n"
              << "Type a message and press Enter to send. Type 'exit' to quit.\n";

    AgentWorkflowCli cli(*manager, std::cin, std::cout);

    // Subscribe to manager events. The callback runs on the workflow's worker
    // thread; it routes every event to cli.handleAgentEngineEvent, which both
    // displays it and signals run()'s blocking wait.
    auto subscription = manager->subscribe(
        [&](const AgentEngineEvent& event) { cli.handleAgentEngineEvent(event); });

    cli.run(agentId);

    // Clean up: detach the subscription, destroy the agent, stop the manager.
    subscription.unsubscribe();
    manager->destroyAgent(agentId);
    manager->stop();

    return 0;
}
