# examples/agent_workflow/CMakeLists.txt
# Interactive CLI for the agent workflow runtime (ported from VideoPlayer).
# Loads a JSON config, creates a production AgentEngine, subscribes to
# manager events, and runs an interactive terminal loop. The API key is read
# from OPENAI_API_KEY (production config) — the fake config runs offline.
add_executable(agent_engine_cli
    agent_workflow_test.cpp
    agent_workflow_cli.cpp
)
target_link_libraries(agent_engine_cli PRIVATE
    agent_engine
    graphflow_engine
    nlohmann_json
)
# Smoke test: run with the fake-provider config (no API key, no network).
add_test(NAME agent_engine_cli_smoke
         COMMAND agent_engine_cli
                 examples/agent_workflow_config.fake.json)
set_tests_properties(agent_engine_cli_smoke PROPERTIES
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

add_executable(graphflow_agent_engine_lifecycle_smoke
    agent_engine_lifecycle_smoke.cpp
)
target_link_libraries(graphflow_agent_engine_lifecycle_smoke PRIVATE
    agent_engine
)
target_compile_definitions(graphflow_agent_engine_lifecycle_smoke PRIVATE
    GRAPHFLOW_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../.."
)
add_test(NAME graphflow_agent_engine_lifecycle_smoke
         COMMAND graphflow_agent_engine_lifecycle_smoke)

# Smoke test for the agent_engine_api pimpl facade: create -> submit ->
# drain events -> destroy via the public Api surface, fake-provider config.
add_executable(graphflow_agent_engine_api_smoke
    agent_engine_api_smoke.cpp
)
target_link_libraries(graphflow_agent_engine_api_smoke PRIVATE
    agent_engine_api
)
target_compile_definitions(graphflow_agent_engine_api_smoke PRIVATE
    GRAPHFLOW_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../.."
)
add_test(NAME graphflow_agent_engine_api_smoke
         COMMAND graphflow_agent_engine_api_smoke)
