cmake_minimum_required(VERSION 3.14)

set(PROJECT_NAME "graphflow_agent_engine")
project(${PROJECT_NAME} LANGUAGES CXX)

set(PLUGIN_NAME "graphflow_agent_engine_plugin")

add_library(${PLUGIN_NAME} SHARED
  "graphflow_agent_engine_plugin.cpp"
  "graphflow_agent_engine_plugin.h"
  "graphflow_agent_engine_plugin_c_api.cpp"
  "include/graphflow_agent_engine/graphflow_agent_engine_plugin_c_api.h"
)
apply_standard_settings(${PLUGIN_NAME})
set_target_properties(${PLUGIN_NAME} PROPERTIES CXX_VISIBILITY_PRESET hidden)
target_compile_features(${PLUGIN_NAME} PUBLIC cxx_std_17)
target_compile_definitions(${PLUGIN_NAME} PRIVATE GRAPHFLOW_AGENT_ENGINE_PLUGIN_IMPL)
target_include_directories(${PLUGIN_NAME} INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
if(MSVC)
  target_compile_options(${PLUGIN_NAME} PRIVATE /utf-8)
endif()

# Resolve the Flutter plugin symlink, then locate the Agent Engine repository
# root containing this SDK.
get_filename_component(GRAPHFLOW_PLUGIN_LINK
  "${CMAKE_CURRENT_LIST_DIR}" DIRECTORY)
if(IS_SYMLINK "${GRAPHFLOW_PLUGIN_LINK}")
  file(READ_SYMLINK "${GRAPHFLOW_PLUGIN_LINK}" GRAPHFLOW_PLUGIN_ROOT)
  if(WIN32)
    # CMake may expose a Windows junction target with the NT path prefix
    # `\??\`; strip it before testing/using the drive-letter path.
    string(REGEX REPLACE "^[/\\\\]+\\?\\?[/\\\\]+" ""
      GRAPHFLOW_PLUGIN_ROOT "${GRAPHFLOW_PLUGIN_ROOT}")
    file(TO_CMAKE_PATH "${GRAPHFLOW_PLUGIN_ROOT}" GRAPHFLOW_PLUGIN_ROOT)
  endif()
  if(NOT IS_ABSOLUTE "${GRAPHFLOW_PLUGIN_ROOT}")
    get_filename_component(GRAPHFLOW_PLUGIN_ROOT
      "${GRAPHFLOW_PLUGIN_LINK}/${GRAPHFLOW_PLUGIN_ROOT}" ABSOLUTE)
  endif()
  get_filename_component(AGENT_ENGINE_ROOT
    "${GRAPHFLOW_PLUGIN_ROOT}/../.." ABSOLUTE)
else()
  get_filename_component(AGENT_ENGINE_ROOT
    "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
endif()
set(GRAPHFLOW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GRAPHFLOW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(AGENT_ENGINE_BUILD_PYTHON_SDK OFF CACHE BOOL "" FORCE)
set(AGENT_ENGINE_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(AGENT_ENGINE_BUILD_TESTS OFF CACHE BOOL "" FORCE)

# Flutter's generated Windows project does not inherit the toolchain normally
# used to build GraphFlow. Prefer an installed vcpkg tree when VCPKG_ROOT is
# available so find_package(CURL) does not accidentally select an MSYS build.
if(WIN32 AND DEFINED ENV{VCPKG_ROOT})
  set(GRAPHFLOW_VCPKG_TRIPLET "x64-windows" CACHE STRING
    "vcpkg triplet used by the GraphFlow Flutter plugin")
  set(_GRAPHFLOW_VCPKG_INSTALLED_DIR
    "$ENV{VCPKG_ROOT}/installed/${GRAPHFLOW_VCPKG_TRIPLET}")
  list(PREPEND CMAKE_PREFIX_PATH
    "${_GRAPHFLOW_VCPKG_INSTALLED_DIR}")
endif()

if(NOT TARGET agent_engine_api)
  add_subdirectory("${AGENT_ENGINE_ROOT}"
    "${CMAKE_CURRENT_BINARY_DIR}/agent-engine" EXCLUDE_FROM_ALL)
endif()

target_link_libraries(${PLUGIN_NAME} PRIVATE flutter flutter_wrapper_plugin agent_engine_api)

set(_GRAPHFLOW_AGENT_ENGINE_RUNTIME_LIBRARIES "")
if(WIN32 AND _GRAPHFLOW_VCPKG_INSTALLED_DIR)
  # vcpkg's imported ZLIB target resolves to its .lib import library. Bundle
  # the actual CURL/ZLIB runtime files from the selected triplet instead.
  set(_GRAPHFLOW_VCPKG_DEBUG_BIN
    "${_GRAPHFLOW_VCPKG_INSTALLED_DIR}/debug/bin")
  set(_GRAPHFLOW_VCPKG_RELEASE_BIN
    "${_GRAPHFLOW_VCPKG_INSTALLED_DIR}/bin")
  if(EXISTS "${_GRAPHFLOW_VCPKG_DEBUG_BIN}/libcurl-d.dll" AND
      EXISTS "${_GRAPHFLOW_VCPKG_RELEASE_BIN}/libcurl.dll")
    list(APPEND _GRAPHFLOW_AGENT_ENGINE_RUNTIME_LIBRARIES
      "$<IF:$<CONFIG:Debug>,${_GRAPHFLOW_VCPKG_DEBUG_BIN}/libcurl-d.dll,${_GRAPHFLOW_VCPKG_RELEASE_BIN}/libcurl.dll>")
  endif()
  if(EXISTS "${_GRAPHFLOW_VCPKG_DEBUG_BIN}/zlibd1.dll" AND
      EXISTS "${_GRAPHFLOW_VCPKG_RELEASE_BIN}/zlib1.dll")
    list(APPEND _GRAPHFLOW_AGENT_ENGINE_RUNTIME_LIBRARIES
      "$<IF:$<CONFIG:Debug>,${_GRAPHFLOW_VCPKG_DEBUG_BIN}/zlibd1.dll,${_GRAPHFLOW_VCPKG_RELEASE_BIN}/zlib1.dll>")
  endif()
endif()
set(graphflow_agent_engine_bundled_libraries
  ${_GRAPHFLOW_AGENT_ENGINE_RUNTIME_LIBRARIES} PARENT_SCOPE)
