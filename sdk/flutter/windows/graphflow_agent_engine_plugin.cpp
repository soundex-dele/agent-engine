#include "graphflow_agent_engine_plugin.h"

#include <flutter/event_channel.h>
#include <flutter/event_stream_handler_functions.h>
#include <flutter/standard_method_codec.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace graphflow_agent_engine {
namespace {

using flutter::EncodableList;
using flutter::EncodableMap;
using flutter::EncodableValue;
using namespace agent_engine::api;

const EncodableMap* AsMap(const EncodableValue* value) {
  return value ? std::get_if<EncodableMap>(value) : nullptr;
}

const EncodableValue* Find(const EncodableMap* map, const char* key) {
  if (!map) return nullptr;
  const auto it = map->find(EncodableValue(key));
  return it == map->end() ? nullptr : &it->second;
}

std::string StringAt(const EncodableMap* map, const char* key) {
  const auto* value = Find(map, key);
  if (!value) return {};
  const auto* text = std::get_if<std::string>(value);
  return text ? *text : std::string();
}

EncodableMap OperationResult(const std::string& status,
                             const std::string& error_message) {
  return {{EncodableValue("status"), EncodableValue(status)},
          {EncodableValue("errorMessage"), EncodableValue(error_message)}};
}

const char* ToString(ApiCreateStatus value) {
  switch (value) {
    case ApiCreateStatus::Accepted: return "accepted";
    case ApiCreateStatus::Stopped: return "stopped";
    case ApiCreateStatus::ConfigurationError: return "configuration_error";
    case ApiCreateStatus::MissingApiKey: return "missing_api_key";
    case ApiCreateStatus::InternalError: return "internal_error";
  }
  return "internal_error";
}
const char* ToString(ApiSubmitStatus value) {
  switch (value) {
    case ApiSubmitStatus::Accepted: return "accepted";
    case ApiSubmitStatus::Busy: return "busy";
    case ApiSubmitStatus::Stopped: return "stopped";
    case ApiSubmitStatus::AgentNotFound: return "agent_not_found";
  }
  return "stopped";
}
const char* ToString(ApiResumeStatus value) {
  switch (value) {
    case ApiResumeStatus::Accepted: return "accepted";
    case ApiResumeStatus::NotWaitingForUser: return "not_waiting_for_user";
    case ApiResumeStatus::AlreadyResolved: return "already_resolved";
    case ApiResumeStatus::Cancelled: return "cancelled";
    case ApiResumeStatus::Stopped: return "stopped";
    case ApiResumeStatus::AgentNotFound: return "agent_not_found";
  }
  return "stopped";
}
const char* ToString(ApiCancelStatus value) {
  switch (value) {
    case ApiCancelStatus::Accepted: return "accepted";
    case ApiCancelStatus::NotRunning: return "not_running";
    case ApiCancelStatus::Stopped: return "stopped";
    case ApiCancelStatus::AgentNotFound: return "agent_not_found";
  }
  return "stopped";
}
const char* ToString(ApiDestroyStatus value) {
  switch (value) {
    case ApiDestroyStatus::Accepted: return "accepted";
    case ApiDestroyStatus::AgentNotFound: return "agent_not_found";
    case ApiDestroyStatus::Stopped: return "stopped";
  }
  return "stopped";
}
const char* ToString(ApiEventType value) {
  switch (value) {
    case ApiEventType::Created: return "created";
    case ApiEventType::Destroyed: return "destroyed";
    case ApiEventType::Started: return "started";
    case ApiEventType::Progress: return "progress";
    case ApiEventType::Question: return "question";
    case ApiEventType::ToolStart: return "tool_start";
    case ApiEventType::ToolEnd: return "tool_end";
    case ApiEventType::CancelRequested: return "cancel_requested";
    case ApiEventType::Cancelled: return "cancelled";
    case ApiEventType::Completed: return "completed";
    case ApiEventType::Failed: return "failed";
  }
  return "failed";
}
const char* ToString(ApiProgressCategory value) {
  switch (value) {
    case ApiProgressCategory::Thinking: return "thinking";
    case ApiProgressCategory::Content: return "content";
    case ApiProgressCategory::Tool: return "tool";
    case ApiProgressCategory::Compact: return "compact";
    case ApiProgressCategory::Skill: return "skill";
    case ApiProgressCategory::Persistence: return "persistence";
    case ApiProgressCategory::Warning: return "warning";
  }
  return "content";
}
const char* ToString(ApiToolCallStatus value) {
  switch (value) {
    case ApiToolCallStatus::Succeeded: return "succeeded";
    case ApiToolCallStatus::Failed: return "failed";
    case ApiToolCallStatus::Cancelled: return "cancelled";
  }
  return "failed";
}
const char* ToString(ApiErrorCode value) {
  switch (value) {
    case ApiErrorCode::None: return "none";
    case ApiErrorCode::Configuration: return "configuration";
    case ApiErrorCode::MissingApiKey: return "missing_api_key";
    case ApiErrorCode::InvalidWorkflow: return "invalid_workflow";
    case ApiErrorCode::Transport: return "transport";
    case ApiErrorCode::Cancelled: return "cancelled";
    case ApiErrorCode::Stopped: return "stopped";
    case ApiErrorCode::Internal: return "internal";
  }
  return "internal";
}

EncodableMap EventToMap(const ApiEvent& event) {
  EncodableMap map{
      {EncodableValue("agentId"), EncodableValue(event.agentId)},
      {EncodableValue("type"), EncodableValue(ToString(event.type))},
      {EncodableValue("requestId"), EncodableValue(static_cast<int64_t>(event.requestId))},
      {EncodableValue("content"), EncodableValue(event.content)},
      {EncodableValue("progressCategory"), EncodableValue(ToString(event.progressCategory))},
      {EncodableValue("toolCallId"), EncodableValue(event.toolCallId)},
      {EncodableValue("queryId"), EncodableValue(event.queryId)},
      {EncodableValue("errorCode"), EncodableValue(ToString(event.errorCode))},
      {EncodableValue("errorMessage"), EncodableValue(event.errorMessage)},
  };
  if (event.type == ApiEventType::Question) {
    EncodableList options;
    for (const auto& option : event.question.options) {
      options.emplace_back(EncodableMap{
          {EncodableValue("label"), EncodableValue(option.label)},
          {EncodableValue("value"), EncodableValue(option.value)},
          {EncodableValue("description"), EncodableValue(option.description)},
      });
    }
    map.emplace(EncodableValue("question"), EncodableMap{
        {EncodableValue("header"), EncodableValue(event.question.header)},
        {EncodableValue("question"), EncodableValue(event.question.question)},
        {EncodableValue("options"), EncodableValue(options)},
    });
  }
  if (event.type == ApiEventType::ToolStart || event.type == ApiEventType::ToolEnd) {
    map.emplace(EncodableValue("toolCall"), EncodableMap{
        {EncodableValue("id"), EncodableValue(event.toolCall.id)},
        {EncodableValue("name"), EncodableValue(event.toolCall.name)},
        {EncodableValue("input"), EncodableValue(event.toolCall.input)},
        {EncodableValue("result"), EncodableValue(event.toolCall.result)},
        {EncodableValue("status"), EncodableValue(ToString(event.toolCall.status))},
        {EncodableValue("errorMessage"), EncodableValue(event.toolCall.errorMessage)},
    });
  }
  if (event.type == ApiEventType::Completed) {
    map.emplace(EncodableValue("usage"), EncodableMap{
        {EncodableValue("promptTokens"), EncodableValue(event.usage.promptTokens)},
        {EncodableValue("completionTokens"), EncodableValue(event.usage.completionTokens)},
        {EncodableValue("totalTokens"), EncodableValue(event.usage.totalTokens)},
    });
  }
  return map;
}

ApiLogLevel ParseLogLevel(const std::string& level) {
  if (level == "trace") return ApiLogLevel::Trace;
  if (level == "debug") return ApiLogLevel::Debug;
  if (level == "warn" || level == "warning") return ApiLogLevel::Warn;
  if (level == "error") return ApiLogLevel::Error;
  if (level == "critical") return ApiLogLevel::Critical;
  return ApiLogLevel::Info;
}

}  // namespace

void GraphflowAgentEnginePlugin::RegisterWithRegistrar(
    flutter::PluginRegistrarWindows* registrar) {
  auto plugin = std::make_unique<GraphflowAgentEnginePlugin>(registrar);
  registrar->AddPlugin(std::move(plugin));
}

GraphflowAgentEnginePlugin::GraphflowAgentEnginePlugin(
    flutter::PluginRegistrarWindows* registrar)
    : registrar_(registrar) {
  auto methods = std::make_unique<flutter::MethodChannel<EncodableValue>>(
      registrar->messenger(), "graphflow_agent_engine/methods",
      &flutter::StandardMethodCodec::GetInstance());
  methods->SetMethodCallHandler(
      [this](const auto& call, auto result) { HandleMethodCall(call, std::move(result)); });

  auto events = std::make_unique<flutter::EventChannel<EncodableValue>>(
      registrar->messenger(), "graphflow_agent_engine/events",
      &flutter::StandardMethodCodec::GetInstance());
  events->SetStreamHandler(
      std::make_unique<flutter::StreamHandlerFunctions<EncodableValue>>(
          [this](const EncodableValue*, std::unique_ptr<flutter::EventSink<EncodableValue>>&& sink) {
            std::lock_guard<std::mutex> lock(sink_mutex_);
            event_sink_ = std::move(sink);
            return nullptr;
          },
          [this](const EncodableValue*) {
            std::lock_guard<std::mutex> lock(sink_mutex_);
            event_sink_.reset();
            return nullptr;
          }));
}

GraphflowAgentEnginePlugin::~GraphflowAgentEnginePlugin() {
  StopEngine();
  std::lock_guard<std::mutex> lock(sink_mutex_);
  event_sink_.reset();
}

void GraphflowAgentEnginePlugin::EnsureEngine() {
  if (engine_) return;
  engine_ = std::make_unique<AgentEngineApi>();
  subscription_ = engine_->subscribe([this](const ApiEvent& event) { SendEvent(event); });
}

void GraphflowAgentEnginePlugin::StopEngine() {
  if (subscription_.unsubscribe) subscription_.unsubscribe();
  subscription_.unsubscribe = {};
  if (engine_) engine_->stop();
  engine_.reset();
}

void GraphflowAgentEnginePlugin::SendEvent(const ApiEvent& event) {
  const auto value = EncodableValue(EventToMap(event));
  std::lock_guard<std::mutex> lock(sink_mutex_);
  if (event_sink_) event_sink_->Success(value);
}

void GraphflowAgentEnginePlugin::HandleMethodCall(
    const flutter::MethodCall<EncodableValue>& call,
    std::unique_ptr<flutter::MethodResult<EncodableValue>> result) {
  const EncodableMap* args = AsMap(call.arguments());
  try {
    if (call.method_name() == "initializeLogging") {
      initializeLogging(ParseLogLevel(StringAt(args, "level")), StringAt(args, "pattern"));
      result->Success(EncodableValue(EncodableMap{}));
      return;
    }
    if (call.method_name() == "stop") {
      StopEngine();
      result->Success(EncodableValue(EncodableMap{}));
      return;
    }

    EnsureEngine();
    if (call.method_name() == "createAgent") {
      Credentials creds;
      if (const auto* credentials = AsMap(Find(args, "credentials"))) {
        creds.apiKey = StringAt(credentials, "apiKey");
        creds.baseUrl = StringAt(credentials, "baseUrl");
        creds.model = StringAt(credentials, "model");
      }
      const auto native = engine_->createAgent(StringAt(args, "configJson"), creds);
      auto out = OperationResult(ToString(native.status), native.errorMessage);
      out.emplace(EncodableValue("agentId"), EncodableValue(native.agentId));
      result->Success(EncodableValue(out));
      return;
    }

    const auto agent_id = StringAt(args, "agentId");
    if (call.method_name() == "destroyAgent") {
      const auto native = engine_->destroyAgent(agent_id);
      result->Success(EncodableValue(OperationResult(ToString(native.status), native.errorMessage)));
    } else if (call.method_name() == "submit") {
      const auto native = engine_->submit(agent_id, ApiUserRequest{StringAt(args, "text")});
      result->Success(EncodableValue(OperationResult(ToString(native.status), native.errorMessage)));
    } else if (call.method_name() == "resume") {
      ApiUserAnswer answer;
      if (const auto* answer_map = AsMap(Find(args, "answer"))) {
        answer.text = StringAt(answer_map, "text");
        if (const auto* raw = Find(answer_map, "selectedValues")) {
          if (const auto* values = std::get_if<EncodableList>(raw)) {
            for (const auto& value : *values) {
              if (const auto* text = std::get_if<std::string>(&value)) answer.selectedValues.push_back(*text);
            }
          }
        }
      }
      const auto native = engine_->resume(agent_id, answer);
      result->Success(EncodableValue(OperationResult(ToString(native.status), native.errorMessage)));
    } else if (call.method_name() == "cancel") {
      const auto native = engine_->cancel(agent_id);
      result->Success(EncodableValue(OperationResult(ToString(native.status), native.errorMessage)));
    } else {
      result->NotImplemented();
    }
  } catch (const std::exception& error) {
    result->Error("native_error", error.what());
  }
}

}  // namespace graphflow_agent_engine
