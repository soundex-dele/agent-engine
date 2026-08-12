// ============================================================================
// agent_engine_bindings — pybind11 module `_agent_engine_native`
// ============================================================================
//
// Sole C++→Python boundary over the stable `agent_engine_api` pimpl facade.
// Includes ONLY `agent_engine/api/agent_engine_api.h` — never any internal
// agent_engine header — so the internal 6-stage refactor can proceed without
// touching this binding.
//
// GIL rules:
//   * The AgentEngineApi methods that can block on the engine worker thread
//     (`create_agent`/`destroy_agent`/`submit`/`resume`/`cancel`/`stop`)
//     release the GIL around the facade call (mirroring the agent_workflow
//     reference binding).
//   * `subscribe` installs a Python callable that the engine invokes on its
//     worker thread. The handler re-acquires the GIL before calling Python and
//     swallows every exception so a Python error can never escape into the C++
//     worker thread (which would terminate the process).
//
// Lifetime note for subscribe(): the Python callable is held in a
// shared_ptr<py::function> captured by the handler lambda. Destroying a
// py::function requires the GIL. That destruction happens when the internal
// subscription is torn down — i.e. when Python code calls
// `subscription.unsubscribe()` (the GIL is held on entry to that bound method)
// or when the `ApiSubscription` wrapper is garbage-collected by Python (GIL
// held during GC). The Python Manager/Engine MUST therefore call
// `unsubscribe()` from a Python thread, never from a non-GC native thread that
// does not hold the GIL.

#include <pybind11/functional.h>
#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <memory>

#include "agent_engine/api/agent_engine_api.h"

namespace py = pybind11;
using namespace agent_engine::api;

PYBIND11_MODULE(_agent_engine_native, m) {
    m.doc() = "Native pybind11 bindings for the agent_engine_api facade";

    // ------------------------------------------------------------------------
    // Logging (process-global; call once at startup)
    // ------------------------------------------------------------------------
    py::enum_<ApiLogLevel>(m, "LogLevel")
        .value("trace", ApiLogLevel::Trace)
        .value("debug", ApiLogLevel::Debug)
        .value("info", ApiLogLevel::Info)
        .value("warn", ApiLogLevel::Warn)
        .value("error", ApiLogLevel::Error)
        .value("critical", ApiLogLevel::Critical);
    m.def("initialize_logging", &initializeLogging,
          py::arg("level") = ApiLogLevel::Info,
          py::arg("pattern") = std::string(),
          py::call_guard<py::gil_scoped_release>(),
          "Configure the process-global logger so engine logs flow. "
          "Idempotent; call once before creating agents.");

    // ------------------------------------------------------------------------
    // Credentials
    // ------------------------------------------------------------------------
    py::class_<Credentials>(m, "Credentials")
        .def(py::init<>())
        .def_readwrite("api_key", &Credentials::apiKey)
        .def_readwrite("base_url", &Credentials::baseUrl)
        .def_readwrite("model", &Credentials::model);

    // ------------------------------------------------------------------------
    // Event taxonomy enums
    // ------------------------------------------------------------------------
    py::enum_<ApiEventType>(m, "ApiEventType")
        .value("created", ApiEventType::Created)
        .value("destroyed", ApiEventType::Destroyed)
        .value("started", ApiEventType::Started)
        .value("progress", ApiEventType::Progress)
        .value("question", ApiEventType::Question)
        .value("permission", ApiEventType::Permission)
        .value("tool_start", ApiEventType::ToolStart)
        .value("tool_end", ApiEventType::ToolEnd)
        .value("cancel_requested", ApiEventType::CancelRequested)
        .value("cancelled", ApiEventType::Cancelled)
        .value("completed", ApiEventType::Completed)
        .value("failed", ApiEventType::Failed);

    py::enum_<ApiProgressCategory>(m, "ApiProgressCategory")
        .value("thinking", ApiProgressCategory::Thinking)
        .value("content", ApiProgressCategory::Content)
        .value("tool", ApiProgressCategory::Tool)
        .value("compact", ApiProgressCategory::Compact)
        .value("skill", ApiProgressCategory::Skill)
        .value("persistence", ApiProgressCategory::Persistence)
        .value("warning", ApiProgressCategory::Warning);

    py::enum_<ApiToolCallStatus>(m, "ApiToolCallStatus")
        .value("succeeded", ApiToolCallStatus::Succeeded)
        .value("failed", ApiToolCallStatus::Failed)
        .value("cancelled", ApiToolCallStatus::Cancelled);

    py::enum_<ApiPermissionLevel>(m, "ApiPermissionLevel")
        .value("safe", ApiPermissionLevel::Safe)
        .value("read_write", ApiPermissionLevel::ReadWrite)
        .value("execution", ApiPermissionLevel::Execution)
        .value("network", ApiPermissionLevel::Network)
        .value("dangerous", ApiPermissionLevel::Dangerous);

    py::enum_<ApiRegisterToolStatus>(m, "ApiRegisterToolStatus")
        .value("accepted", ApiRegisterToolStatus::Accepted)
        .value("invalid_definition", ApiRegisterToolStatus::InvalidDefinition)
        .value("registration_closed", ApiRegisterToolStatus::RegistrationClosed)
        .value("stopped", ApiRegisterToolStatus::Stopped);

    py::enum_<ApiErrorCode>(m, "ApiErrorCode")
        .value("none", ApiErrorCode::None)
        .value("configuration", ApiErrorCode::Configuration)
        .value("missing_api_key", ApiErrorCode::MissingApiKey)
        .value("invalid_workflow", ApiErrorCode::InvalidWorkflow)
        .value("transport", ApiErrorCode::Transport)
        .value("cancelled", ApiErrorCode::Cancelled)
        .value("stopped", ApiErrorCode::Stopped)
        .value("internal", ApiErrorCode::Internal);

    // ------------------------------------------------------------------------
    // Operation status enums
    // ------------------------------------------------------------------------
    py::enum_<ApiCreateStatus>(m, "ApiCreateStatus")
        .value("accepted", ApiCreateStatus::Accepted)
        .value("stopped", ApiCreateStatus::Stopped)
        .value("configuration_error", ApiCreateStatus::ConfigurationError)
        .value("missing_api_key", ApiCreateStatus::MissingApiKey)
        .value("internal_error", ApiCreateStatus::InternalError);

    py::enum_<ApiSubmitStatus>(m, "ApiSubmitStatus")
        .value("accepted", ApiSubmitStatus::Accepted)
        .value("busy", ApiSubmitStatus::Busy)
        .value("stopped", ApiSubmitStatus::Stopped)
        .value("agent_not_found", ApiSubmitStatus::AgentNotFound);

    py::enum_<ApiResumeStatus>(m, "ApiResumeStatus")
        .value("accepted", ApiResumeStatus::Accepted)
        .value("not_waiting_for_user", ApiResumeStatus::NotWaitingForUser)
        .value("already_resolved", ApiResumeStatus::AlreadyResolved)
        .value("cancelled", ApiResumeStatus::Cancelled)
        .value("stopped", ApiResumeStatus::Stopped)
        .value("agent_not_found", ApiResumeStatus::AgentNotFound);

    py::enum_<ApiCancelStatus>(m, "ApiCancelStatus")
        .value("accepted", ApiCancelStatus::Accepted)
        .value("not_running", ApiCancelStatus::NotRunning)
        .value("stopped", ApiCancelStatus::Stopped)
        .value("agent_not_found", ApiCancelStatus::AgentNotFound);

    py::enum_<ApiDestroyStatus>(m, "ApiDestroyStatus")
        .value("accepted", ApiDestroyStatus::Accepted)
        .value("agent_not_found", ApiDestroyStatus::AgentNotFound)
        .value("stopped", ApiDestroyStatus::Stopped);

    // ------------------------------------------------------------------------
    // POD structs
    // ------------------------------------------------------------------------
    py::class_<ApiTokenUsage>(m, "ApiTokenUsage")
        .def(py::init<>())
        .def_readwrite("prompt_tokens", &ApiTokenUsage::promptTokens)
        .def_readwrite("completion_tokens", &ApiTokenUsage::completionTokens)
        .def_readwrite("total_tokens", &ApiTokenUsage::totalTokens);

    py::class_<ApiQuestionOption>(m, "ApiQuestionOption")
        .def(py::init<>())
        .def_readwrite("label", &ApiQuestionOption::label)
        .def_readwrite("value", &ApiQuestionOption::value)
        .def_readwrite("description", &ApiQuestionOption::description);

    py::class_<ApiQuestion>(m, "ApiQuestion")
        .def(py::init<>())
        .def_readwrite("header", &ApiQuestion::header)
        .def_readwrite("question", &ApiQuestion::question)
        .def_readwrite("options", &ApiQuestion::options);

    py::class_<ApiToolCall>(m, "ApiToolCall")
        .def(py::init<>())
        .def_readwrite("id", &ApiToolCall::id)
        .def_readwrite("name", &ApiToolCall::name)
        .def_readwrite("input", &ApiToolCall::input)
        .def_readwrite("result", &ApiToolCall::result)
        .def_readwrite("status", &ApiToolCall::status)
        .def_readwrite("error_message", &ApiToolCall::errorMessage);

    py::class_<ApiPermissionRequest>(m, "ApiPermissionRequest")
        .def(py::init<>())
        .def_readwrite("tool_call", &ApiPermissionRequest::toolCall)
        .def_readwrite("level", &ApiPermissionRequest::level)
        .def_readwrite("reason", &ApiPermissionRequest::reason);

    py::class_<ApiToolDefinition>(m, "ApiToolDefinition")
        .def(py::init<>())
        .def_readwrite("name", &ApiToolDefinition::name)
        .def_readwrite("description", &ApiToolDefinition::description)
        .def_readwrite("input_schema", &ApiToolDefinition::inputSchema)
        .def_readwrite("permission", &ApiToolDefinition::permission)
        .def_readwrite("concurrency_safe", &ApiToolDefinition::concurrencySafe)
        .def_readwrite("read_only", &ApiToolDefinition::readOnly);

    py::class_<ApiToolContext>(m, "ApiToolContext")
        .def(py::init<>())
        .def_readwrite("request_id", &ApiToolContext::requestId)
        .def_readwrite("cancellation_requested",
                       &ApiToolContext::cancellationRequested);

    py::class_<ApiToolResult>(m, "ApiToolResult")
        .def(py::init<>())
        .def_readwrite("success", &ApiToolResult::success)
        .def_readwrite("result_json", &ApiToolResult::resultJson)
        .def_readwrite("error_message", &ApiToolResult::errorMessage);

    py::class_<ApiEvent>(m, "ApiEvent")
        .def(py::init<>())
        .def_readwrite("agent_id", &ApiEvent::agentId)
        .def_readwrite("type", &ApiEvent::type)
        .def_readwrite("request_id", &ApiEvent::requestId)
        .def_readwrite("content", &ApiEvent::content)
        .def_readwrite("progress_category", &ApiEvent::progressCategory)
        .def_readwrite("tool_call_id", &ApiEvent::toolCallId)
        .def_readwrite("query_id", &ApiEvent::queryId)
        .def_readwrite("question", &ApiEvent::question)
        .def_readwrite("permission", &ApiEvent::permission)
        .def_readwrite("tool_call", &ApiEvent::toolCall)
        .def_readwrite("usage", &ApiEvent::usage)
        .def_readwrite("error_code", &ApiEvent::errorCode)
        .def_readwrite("error_message", &ApiEvent::errorMessage);

    // Result structs ---------------------------------------------------------
    py::class_<ApiCreateResult>(m, "ApiCreateResult")
        .def(py::init<>())
        .def_readwrite("status", &ApiCreateResult::status)
        .def_readwrite("agent_id", &ApiCreateResult::agentId)
        .def_readwrite("error_message", &ApiCreateResult::errorMessage);

    py::class_<ApiSubmitResult>(m, "ApiSubmitResult")
        .def(py::init<>())
        .def_readwrite("status", &ApiSubmitResult::status)
        .def_readwrite("error_message", &ApiSubmitResult::errorMessage);

    py::class_<ApiResumeResult>(m, "ApiResumeResult")
        .def(py::init<>())
        .def_readwrite("status", &ApiResumeResult::status)
        .def_readwrite("error_message", &ApiResumeResult::errorMessage);

    py::class_<ApiCancelResult>(m, "ApiCancelResult")
        .def(py::init<>())
        .def_readwrite("status", &ApiCancelResult::status)
        .def_readwrite("error_message", &ApiCancelResult::errorMessage);

    py::class_<ApiDestroyResult>(m, "ApiDestroyResult")
        .def(py::init<>())
        .def_readwrite("status", &ApiDestroyResult::status)
        .def_readwrite("error_message", &ApiDestroyResult::errorMessage);

    py::class_<ApiRegisterToolResult>(m, "ApiRegisterToolResult")
        .def(py::init<>())
        .def_readwrite("status", &ApiRegisterToolResult::status)
        .def_readwrite("error_message", &ApiRegisterToolResult::errorMessage);

    // Request / answer payloads ---------------------------------------------
    py::class_<ApiUserRequest>(m, "ApiUserRequest")
        .def(py::init<>())
        .def_readwrite("text", &ApiUserRequest::text)
        .def_readwrite("system_prompt", &ApiUserRequest::systemPrompt)
        .def_readwrite("preload_skills", &ApiUserRequest::preloadSkills);

    py::class_<ApiUserAnswer>(m, "ApiUserAnswer")
        .def(py::init<>())
        .def_readwrite("text", &ApiUserAnswer::text)
        .def_readwrite("selected_values", &ApiUserAnswer::selectedValues);

    // Subscription handle ----------------------------------------------------
    // Exposes only the `unsubscribe()` method — the wrapped std::function is
    // not exposed as a read/write attribute. Calling `unsubscribe()` detaches
    // the handler; its captured shared_ptr<py::function> is then destroyed on
    // the Python thread that called it (GIL held), as documented at top.
    py::class_<ApiSubscription>(m, "ApiSubscription")
        .def(py::init<>())
        .def("unsubscribe", [](ApiSubscription& s) {
            if (s.unsubscribe) s.unsubscribe();
        });

    // ------------------------------------------------------------------------
    // AgentEngineApi
    // ------------------------------------------------------------------------
    py::class_<AgentEngineApi>(m, "AgentEngineApi")
        .def(py::init<>())
        .def("register_tool",
             [](AgentEngineApi& self, const ApiToolDefinition& definition,
                py::function callback) {
                 // Tool callbacks may be released by the native stop path on
                 // a worker thread. The custom deleter reacquires the GIL;
                 // after interpreter shutdown it intentionally leaks instead
                 // of touching a dead Python runtime.
                 auto cb = std::shared_ptr<py::function>(
                     new py::function(std::move(callback)),
                     [](py::function* value) {
                         if (!Py_IsInitialized()) return;
                         py::gil_scoped_acquire gil;
                         delete value;
                     });
                 ApiToolHandler handler =
                     [cb](const std::string& input,
                          const ApiToolContext& context) {
                         py::gil_scoped_acquire gil;
                         try {
                             return (*cb)(input, context).cast<ApiToolResult>();
                         } catch (py::error_already_set& e) {
                             ApiToolResult result;
                             result.success = false;
                             result.errorMessage = e.what();
                             e.restore();
                             PyErr_Clear();
                             return result;
                         } catch (const std::exception& e) {
                             ApiToolResult result;
                             result.success = false;
                             result.errorMessage = e.what();
                             return result;
                         }
                     };
                 return self.registerTool(definition, std::move(handler));
             },
             py::arg("definition"), py::arg("callback"))
        .def("create_agent",
             [](AgentEngineApi& self, const std::string& configJson,
                const Credentials& creds) {
                 py::gil_scoped_release release;
                 return self.createAgent(configJson, creds);
             },
             py::arg("config_json"), py::arg("creds"))
        .def("destroy_agent",
             [](AgentEngineApi& self, const std::string& agentId) {
                 py::gil_scoped_release release;
                 return self.destroyAgent(agentId);
             },
             py::arg("agent_id"))
        .def("submit",
             [](AgentEngineApi& self, const std::string& agentId,
                const ApiUserRequest& request) {
                 py::gil_scoped_release release;
                 return self.submit(agentId, request);
             },
             py::arg("agent_id"), py::arg("request"))
        .def("resume",
             [](AgentEngineApi& self, const std::string& agentId,
                const ApiUserAnswer& answer) {
                 py::gil_scoped_release release;
                 return self.resume(agentId, answer);
             },
             py::arg("agent_id"), py::arg("answer"))
        .def("cancel",
             [](AgentEngineApi& self, const std::string& agentId) {
                 py::gil_scoped_release release;
                 return self.cancel(agentId);
             },
             py::arg("agent_id"))
        .def("stop",
             [](AgentEngineApi& self) {
                 py::gil_scoped_release release;
                 self.stop();
             })
        .def("subscribe",
             [](AgentEngineApi& self, py::function callback) {
                 // Hold the Python callable in a shared_ptr so the handler
                 // lambda (which fires on the engine worker thread) can safely
                 // invoke it under the GIL. The shared_ptr is captured by
                 // value into the std::function the facade stores; the last
                 // copy dies when the subscription is torn down (see top).
                 auto cb = std::make_shared<py::function>(std::move(callback));
                 ApiEventHandler handler = [cb](const ApiEvent& ev) {
                     py::gil_scoped_acquire gil;
                     try {
                         (*cb)(ev);
                     } catch (py::error_already_set&) {
                         // Swallow — a Python exception must never escape into
                         // the C++ worker thread.
                     } catch (...) {
                         // Swallow everything else too.
                     }
                 };
                 return self.subscribe(std::move(handler));
             },
             py::arg("callback"));
}
