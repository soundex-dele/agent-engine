#ifndef FLUTTER_PLUGIN_GRAPHFLOW_AGENT_ENGINE_PLUGIN_H_
#define FLUTTER_PLUGIN_GRAPHFLOW_AGENT_ENGINE_PLUGIN_H_

#include <memory>
#include <mutex>
#include <string>

#include <flutter/event_sink.h>
#include <flutter/method_channel.h>
#include <flutter/plugin_registrar_windows.h>

#include <agent_engine/api/agent_engine_api.h>

namespace graphflow_agent_engine {

class GraphflowAgentEnginePlugin : public flutter::Plugin {
 public:
  static void RegisterWithRegistrar(flutter::PluginRegistrarWindows* registrar);

  explicit GraphflowAgentEnginePlugin(flutter::PluginRegistrarWindows* registrar);
  ~GraphflowAgentEnginePlugin() override;
  GraphflowAgentEnginePlugin(const GraphflowAgentEnginePlugin&) = delete;
  GraphflowAgentEnginePlugin& operator=(const GraphflowAgentEnginePlugin&) = delete;

 private:
  void HandleMethodCall(
      const flutter::MethodCall<flutter::EncodableValue>& method_call,
      std::unique_ptr<flutter::MethodResult<flutter::EncodableValue>> result);
  void EnsureEngine();
  void StopEngine();
  void SendEvent(const agent_engine::api::ApiEvent& event);

  flutter::PluginRegistrarWindows* registrar_;
  std::unique_ptr<agent_engine::api::AgentEngineApi> engine_;
  agent_engine::api::ApiSubscription subscription_;
  std::mutex sink_mutex_;
  std::unique_ptr<flutter::EventSink<flutter::EncodableValue>> event_sink_;
};

}  // namespace graphflow_agent_engine

#endif
