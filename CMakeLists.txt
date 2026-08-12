cmake_minimum_required(VERSION 3.16)
project(agent_engine VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    add_compile_options(/FS /utf-8)
endif()
if(WIN32)
    add_compile_definitions(WIN32_LEAN_AND_MEAN _UNICODE UNICODE NOMINMAX)
endif()

if(NOT TARGET graphflow_engine)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/vendor/graphflow-cpp/CMakeLists.txt")
        message(FATAL_ERROR
            "graphflow-cpp submodule is missing. Run: git submodule update --init --recursive")
    endif()
    set(GRAPHFLOW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GRAPHFLOW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    add_subdirectory(vendor/graphflow-cpp)
endif()

find_package(CURL REQUIRED)
find_package(Threads REQUIRED)

set(agent_engine_SRC
    src/core/system_prompt_sections.cpp
    src/llm/llm_manager.cpp
    src/llm/sse_parser.cpp
    src/llm/providers/anthropic_provider.cpp
    src/llm/providers/fake_llm_provider.cpp
    src/llm/providers/openai_llm_provider.cpp
    src/skills/skill_loader.cpp
    src/skills/skill_parser.cpp
    src/skills/skills_manager.cpp
    src/skills/bundled_skills/bundled_skills.cpp
    src/tools/agent_tool.cpp
    src/tools/ask_user_question_tool.cpp
    src/tools/bash_tool.cpp
    src/composition/default_tool_wiring.cpp
    src/tools/edit_tool.cpp
    src/tools/file_tools.cpp
    src/tools/glob_tool.cpp
    src/tools/grep_tool.cpp
    src/tools/permission_manager.cpp
    src/tools/plan_mode_tool.cpp
    src/tools/skill_tool.cpp
    src/tools/todo_write_tool.cpp
    src/tools/tool_manager.cpp
    src/tools/tool_orchestrator.cpp
    src/tools/web_fetch_tool.cpp
    src/tools/web_search_tool.cpp
    src/commands/command_registry.cpp
    src/agent_workflow.cpp
    src/agent_config.cpp
    src/agent_engine.cpp
    src/composition/agent_runtime_dependencies.cpp
    src/runtime/agent_id_generator.cpp
    src/runtime/agent_runtime_context.cpp
    src/runtime/engine_subagent_executor.cpp
    src/runtime/serial_executor.cpp
    src/runtime/transcript_store.cpp
    src/runtime/workflow_graph_validator.cpp
    src/protocol/chat_completion_codec.cpp
    src/protocol/curl_http_client.cpp
    src/nodes/agent_workflow_node.cpp
    src/nodes/node_contracts.cpp
    src/nodes/node_creators.cpp
    src/nodes/user_input_node.cpp
    src/nodes/query_initialization_node.cpp
    src/nodes/skill_discovery_node.cpp
    src/nodes/history_trim_node.cpp
    src/nodes/auto_compact_node.cpp
    src/nodes/function_result_clearing_node.cpp
    src/nodes/system_prompt_assembly_node.cpp
    src/nodes/claw_llm_node.cpp
    src/nodes/assistant_dispatch_node.cpp
    src/nodes/tool_handling_node.cpp
    src/nodes/final_response_node.cpp
    src/nodes/error_node.cpp
    src/nodes/transcript_persistence_node.cpp
)

add_library(agent_engine STATIC ${agent_engine_SRC})
target_include_directories(agent_engine PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}
)
target_link_libraries(agent_engine PUBLIC
    graphflow_engine CURL::libcurl Threads::Threads nlohmann_json utoolkit_logging)
add_library(agent-engine::agent-engine ALIAS agent_engine)

add_subdirectory(api)

option(AGENT_ENGINE_BUILD_PYTHON_SDK "Build the Python SDK native module" OFF)
if(AGENT_ENGINE_BUILD_PYTHON_SDK)
    add_subdirectory(sdk/python)
endif()

option(AGENT_ENGINE_BUILD_EXAMPLES "Build Agent Engine examples" ON)
if(AGENT_ENGINE_BUILD_EXAMPLES)
    enable_testing()
    add_subdirectory(examples/cli)
endif()

option(AGENT_ENGINE_BUILD_TESTS "Build Agent Engine tests" OFF)
if(AGENT_ENGINE_BUILD_TESTS)
    enable_testing()
    find_package(GTest CONFIG REQUIRED)
    add_subdirectory(tests)
endif()
