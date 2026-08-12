find_package(pybind11 CONFIG REQUIRED)

pybind11_add_module(_agent_engine_native src/agent_engine_bindings.cpp)
target_link_libraries(_agent_engine_native PRIVATE agent_engine_api)

set(_AGENT_ENGINE_PYTHON_PACKAGE
    "${CMAKE_CURRENT_SOURCE_DIR}/graphflow_agent_engine")
set_target_properties(_agent_engine_native PROPERTIES
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY "${_AGENT_ENGINE_PYTHON_PACKAGE}"
    RUNTIME_OUTPUT_DIRECTORY "${_AGENT_ENGINE_PYTHON_PACKAGE}"
)
foreach(config IN ITEMS DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(_agent_engine_native PROPERTIES
        "LIBRARY_OUTPUT_DIRECTORY_${config}" "${_AGENT_ENGINE_PYTHON_PACKAGE}"
        "RUNTIME_OUTPUT_DIRECTORY_${config}" "${_AGENT_ENGINE_PYTHON_PACKAGE}"
    )
endforeach()
