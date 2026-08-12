#include "include/graphflow_agent_engine/graphflow_agent_engine_plugin_c_api.h"

#include <flutter/plugin_registrar_windows.h>

#include "graphflow_agent_engine_plugin.h"

void GraphflowAgentEnginePluginCApiRegisterWithRegistrar(
    FlutterDesktopPluginRegistrarRef registrar) {
  graphflow_agent_engine::GraphflowAgentEnginePlugin::RegisterWithRegistrar(
      flutter::PluginRegistrarManager::GetInstance()
          ->GetRegistrar<flutter::PluginRegistrarWindows>(registrar));
}
