# engine/agent_engine/api/CMakeLists.txt
#
# agent_engine_api — stable pimpl facade (STATIC) over agent_engine.
#
# This is the sole C++ boundary the pybind11 binding includes. It links
# agent_engine and flattens the internal AgentEvent variant into the flat,
# ABI-stable Api* POD types declared in api/include. The internal refactor can
# proceed without touching this surface.
#
# Not gated: this is an internal C++ target. Python gating happens later at the
# pybind level.
add_library(agent_engine_api STATIC
    src/agent_engine_api.cpp
)
target_include_directories(agent_engine_api PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(agent_engine_api PUBLIC
    agent_engine
    nlohmann_json
)
