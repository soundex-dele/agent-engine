#ifndef AGENT_ENGINE_API_AGENT_ENGINE_API_H
#define AGENT_ENGINE_API_AGENT_ENGINE_API_H

// ============================================================================
// agent_engine_api — stable pimpl facade over agent_engine::AgentEngine
// ============================================================================
//
// This is the SOLE header the pybind11 binding (#sdk/python/src/
// agent_engine_bindings.cpp) is allowed to include. It hides every internal
// type (AgentEngine / IAgentFactory / AgentRuntimeDependencies / the
// AgentEvent variant) behind opaque, flat, ABI-stable POD types. The internal
// 6-stage refactor can proceed without touching this surface or the binding.
//
// Surface shape mirrors the async AgentEngine: createAgent / destroyAgent /
// submit / resume / cancel / subscribe / stop. The Python sync Engine.query()
// is implemented in Python on top of this async surface (thin-facade design).

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace agent_engine::api {

// ----------------------------------------------------------------------------
// Credentials — injected at createAgent time, kept out of behavior config.
// Empty fields fall back to env (ANTHROPIC_API_KEY/OPENAI_API_KEY) and config.
// ----------------------------------------------------------------------------
struct Credentials {
    std::string apiKey;
    std::string baseUrl;
    std::string model;
};

// ----------------------------------------------------------------------------
// Logging — initialize the process-global logger.
// ----------------------------------------------------------------------------
//
// agent_engine internals log through the utoolkit::logging::Logger singleton
// (the LOG_* macros in utils/logger.h always route to it). Until Initialize()
// is called the logger is a no-op, so the Python SDK ships silently. This free
// function (logging is process-global, not per-AgentEngineApi) configures the
// singleton so facade consumers can enable engine logs without depending on
// utoolkit directly. Idempotent; call once at startup, before creating agents.
enum class ApiLogLevel { Trace, Debug, Info, Warn, Error, Critical };

void initializeLogging(ApiLogLevel level = ApiLogLevel::Info,
                       const std::string& pattern = "");

// ----------------------------------------------------------------------------
// Event taxonomy — flat projection of the internal AgentEvent variant.
// ----------------------------------------------------------------------------
enum class ApiEventType {
    Created,          // AgentCreated
    Destroyed,        // AgentDestroyed
    Started,          // RequestStarted
    Progress,         // RequestProgress (streaming text/thinking/tool progress)
    Question,         // UserQuestionAsked (mid-turn ask_user pause)
    Permission,       // ToolPermissionRequested (explicit allow/deny pause)
    ToolStart,        // ToolCallStarted
    ToolEnd,          // ToolCallCompleted
    CancelRequested,  // CancellationRequested
    Cancelled,        // RequestCancelled
    Completed,        // RequestCompleted (terminal success)
    Failed,           // RequestFailed (terminal failure)
};

enum class ApiProgressCategory {
    Thinking, Content, Tool, Compact, Skill, Persistence, Warning
};

enum class ApiToolCallStatus { Succeeded, Failed, Cancelled };

enum class ApiPermissionLevel { Safe, ReadWrite, Execution, Network, Dangerous };

enum class ApiErrorCode {
    None, Configuration, MissingApiKey, InvalidWorkflow,
    Transport, Cancelled, Stopped, Internal
};

struct ApiTokenUsage {
    int promptTokens = 0;
    int completionTokens = 0;
    int totalTokens = 0;
};

struct ApiQuestionOption {
    std::string label;
    std::string value;
    std::string description;
};

struct ApiQuestion {
    std::string header;
    std::string question;
    std::vector<ApiQuestionOption> options;
};

struct ApiToolCall {
    std::string id;
    std::string name;
    std::string input;            // tool input (arguments)
    std::string result;           // ToolEnd result (JSON string)
    ApiToolCallStatus status = ApiToolCallStatus::Succeeded;
    std::string errorMessage;     // ToolEnd error message
};

struct ApiPermissionRequest {
    ApiToolCall toolCall;
    ApiPermissionLevel level = ApiPermissionLevel::Safe;
    std::string reason;
};

// Callback-backed tool registration. Registrations are manager-wide and must
// be completed before the first successful createAgent().
struct ApiToolDefinition {
    std::string name;
    std::string description;
    std::string inputSchema;
    ApiPermissionLevel permission = ApiPermissionLevel::Safe;
    bool concurrencySafe = false;
    bool readOnly = false;
};

struct ApiToolContext {
    std::uint64_t requestId = 0;
    bool cancellationRequested = false;
};

struct ApiToolResult {
    bool success = true;
    std::string resultJson;
    std::string errorMessage;
};

using ApiToolHandler = std::function<ApiToolResult(
    const std::string&, const ApiToolContext&)>;

enum class ApiRegisterToolStatus {
    Accepted, InvalidDefinition, RegistrationClosed, Stopped
};

struct ApiRegisterToolResult {
    ApiRegisterToolStatus status = ApiRegisterToolStatus::InvalidDefinition;
    std::string errorMessage;
};

struct ApiEvent {
    std::string agentId;
    ApiEventType type = ApiEventType::Started;
    std::uint64_t requestId = 0;

    std::string content;          // Started.text / Progress.text / Completed.content / Failed.message

    // Progress
    ApiProgressCategory progressCategory = ApiProgressCategory::Content;
    std::string toolCallId;
    std::string queryId;

    // Question
    ApiQuestion question;

    // Permission
    ApiPermissionRequest permission;

    // Tool
    ApiToolCall toolCall;

    // Completed
    ApiTokenUsage usage;

    // Failed
    ApiErrorCode errorCode = ApiErrorCode::None;
    std::string errorMessage;
};

using ApiEventHandler = std::function<void(const ApiEvent&)>;

// ----------------------------------------------------------------------------
// Operation status enums (mirror internal Submit/Resume/Cancel/Destroy).
// ----------------------------------------------------------------------------
enum class ApiCreateStatus  { Accepted, Stopped, ConfigurationError, MissingApiKey, InternalError };
enum class ApiSubmitStatus  { Accepted, Busy, Stopped, AgentNotFound };
enum class ApiResumeStatus  { Accepted, NotWaitingForUser, AlreadyResolved, Cancelled, Stopped, AgentNotFound };
enum class ApiCancelStatus  { Accepted, NotRunning, Stopped, AgentNotFound };
enum class ApiDestroyStatus { Accepted, AgentNotFound, Stopped };

struct ApiCreateResult {
    ApiCreateStatus status = ApiCreateStatus::Accepted;
    std::string agentId;
    std::string errorMessage;
};
struct ApiSubmitResult  { ApiSubmitStatus  status = ApiSubmitStatus::Stopped;  std::string errorMessage; };
struct ApiResumeResult  { ApiResumeStatus  status = ApiResumeStatus::Stopped;  std::string errorMessage; };
struct ApiCancelResult  { ApiCancelStatus  status = ApiCancelStatus::Stopped;  std::string errorMessage; };
struct ApiDestroyResult { ApiDestroyStatus status = ApiDestroyStatus::Stopped; std::string errorMessage; };

// ----------------------------------------------------------------------------
// Request / answer payloads.
// ----------------------------------------------------------------------------
struct ApiUserRequest {
    std::string text;
    std::string systemPrompt;
    std::vector<std::string> preloadSkills;
};
struct ApiUserAnswer {
    std::string text;
    std::vector<std::string> selectedValues;
};

// ----------------------------------------------------------------------------
// Subscription handle — call unsubscribe() to detach.
// ----------------------------------------------------------------------------
struct ApiSubscription {
    std::function<void()> unsubscribe;
};

// ----------------------------------------------------------------------------
// AgentEngineApi (pimpl)
// ----------------------------------------------------------------------------
//
// createAgent parses configJson via AgentConfig::fromJson + validate(), sets
// the Credentials override on the production factory, then delegates to the
// internal AgentEngine. subscribe() registers a manager-level handler that
// receives one ApiEvent per internal AgentEvent (variant flattened). The
// handler fires on the engine worker thread; the binding re-acquires the GIL.
class AgentEngineApi {
public:
    AgentEngineApi();
    ~AgentEngineApi() noexcept;  // calls stop(); joins workers on a consumer thread

    AgentEngineApi(AgentEngineApi&&) noexcept;
    AgentEngineApi& operator=(AgentEngineApi&&) noexcept;
    AgentEngineApi(const AgentEngineApi&) = delete;
    AgentEngineApi& operator=(const AgentEngineApi&) = delete;

    ApiCreateResult  createAgent(const std::string& configJson, const Credentials& creds);
    ApiRegisterToolResult registerTool(ApiToolDefinition definition,
                                       ApiToolHandler handler);
    ApiDestroyResult destroyAgent(const std::string& agentId);
    ApiSubmitResult  submit(const std::string& agentId, const ApiUserRequest& request);
    ApiResumeResult  resume(const std::string& agentId, const ApiUserAnswer& answer);
    ApiCancelResult  cancel(const std::string& agentId);
    ApiSubscription  subscribe(ApiEventHandler handler);
    void             stop() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace agent_engine::api

#endif  // AGENT_ENGINE_API_AGENT_ENGINE_API_H
