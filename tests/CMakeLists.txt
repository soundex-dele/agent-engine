include(GoogleTest)

add_executable(agent_engine_tests
    agent_engine_lifecycle_test.cpp
    assistant_dispatch_node_test.cpp
    openai_llm_provider_test.cpp
    subagent_depth_test.cpp
    sse_parser_test.cpp
    anthropic_streaming_test.cpp
    skills_test.cpp
    permission_flow_test.cpp
    transcript_store_test.cpp
    tool_orchestrator_test.cpp
)
target_link_libraries(agent_engine_tests PRIVATE
    agent_engine GTest::gtest GTest::gtest_main)
target_compile_definitions(agent_engine_tests PRIVATE
    GRAPHFLOW_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/..")
gtest_discover_tests(agent_engine_tests)

add_executable(agent_engine_public_api_compile_test
    agent_engine_public_api_compile_test.cpp)
target_link_libraries(agent_engine_public_api_compile_test PRIVATE agent_engine)
add_test(NAME agent_engine_public_api_compile_test
    COMMAND agent_engine_public_api_compile_test)
