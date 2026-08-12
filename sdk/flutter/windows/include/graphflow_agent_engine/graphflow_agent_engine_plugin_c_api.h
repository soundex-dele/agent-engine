#ifndef FLUTTER_PLUGIN_GRAPHFLOW_AGENT_ENGINE_PLUGIN_C_API_H_
#define FLUTTER_PLUGIN_GRAPHFLOW_AGENT_ENGINE_PLUGIN_C_API_H_

#include <flutter_plugin_registrar.h>

#ifdef GRAPHFLOW_AGENT_ENGINE_PLUGIN_IMPL
#define GRAPHFLOW_AGENT_ENGINE_PLUGIN_EXPORT __declspec(dllexport)
#else
#define GRAPHFLOW_AGENT_ENGINE_PLUGIN_EXPORT __declspec(dllimport)
#endif
#if defined(__cplusplus)
extern "C" {
#endif

GRAPHFLOW_AGENT_ENGINE_PLUGIN_EXPORT void GraphflowAgentEnginePluginCApiRegisterWithRegistrar(
    FlutterDesktopPluginRegistrarRef registrar);

#if defined(__cplusplus)
}
#endif

#endif
