// ============================================================================
// agent_engine_api — pimpl facade implementation over agent_engine::AgentEngine
// ============================================================================
//
// This is the C++ boundary that the pybind11 binding (#sdk/python/src/
// agent_engine_bindings.cpp) will call into. It owns a
// ProductionAgentFactory + AgentEngine, flattens the internal AgentEvent
// variant into the flat ApiEvent POD, and maps the internal status enums to
// the public Api* enums. The internal 6-stage refactor can proceed without
// touching this file or the binding — only this .cpp knows about internal
// types.
//
// Pattern mirrors VideoPlayer/api/agent_workflow_api.cpp (pimpl + Overloaded
// visit + event flattening + status mapping).

#include "agent_engine/api/agent_engine_api.h"

#include <memory>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_engine/agent_engine.h"              // AgentEngine, ProductionAgentFactory, Credentials
#include "agent_engine/agent_config.h"              // AgentConfig
#include "agent_engine/core/types.h"                // ToolCall, TokenUsage
#include "agent_engine/protocol/result.h"           // ErrorCode, AgentError, AgentWorkflowException
#include "agent_engine/runtime/agent_events.h"      // AgentEngineEvent, AgentEvent variant + alternatives
#include "agent_engine/tools/tool_manager.h"        // ToolExecutionContext
#include "agent_engine/runtime/workflow_api_types.h"  // Submit/Resume/Cancel/Destroy status enums
#include "utoolkit/logging/logger.h"                  // Logger singleton (process-global logging)

namespace agent_engine::api {

// ----------------------------------------------------------------------------
// initializeLogging — configure the process-global utoolkit logger so engine
// logs (emitted by the LOG_* macros) actually flow. Free function: logging is
// process-global, not per-AgentEngineApi instance. An empty pattern selects a
// sensible default (the same one the CLI uses).
// ----------------------------------------------------------------------------
void initializeLogging(ApiLogLevel level, const std::string& pattern) {
    namespace ul = utoolkit::logging;
    ul::LogLevel ulLevel = ul::LogLevel::Info;
    switch (level) {
        case ApiLogLevel::Trace:    ulLevel = ul::LogLevel::Trace; break;
        case ApiLogLevel::Debug:    ulLevel = ul::LogLevel::Debug; break;
        case ApiLogLevel::Info:     ulLevel = ul::LogLevel::Info; break;
        case ApiLogLevel::Warn:     ulLevel = ul::LogLevel::Warn; break;
        case ApiLogLevel::Error:    ulLevel = ul::LogLevel::Error; break;
        case ApiLogLevel::Critical: ulLevel = ul::LogLevel::Critical; break;
    }
    const std::string pat = pattern.empty()
        ? "[%Y-%m-%d %H:%M:%S.%e] [%n] [%^%l%$] [%t] %v"
        : pattern;
    ul::Logger::GetInstance().Initialize("graphflow_agent_engine", pat, ulLevel);
}

namespace {

// std::visit helper for the AgentEvent variant.
template <class... Ts> struct Overloaded : Ts... { using Ts::operator()...; };
template <class... Ts> Overloaded(Ts...) -> Overloaded<Ts...>;

// ============================================================================
// Enum mappers: internal -> public Api*
// ============================================================================

ApiProgressCategory toApiProgressCategory(agent_engine::ProgressCategory c) {
    using P = agent_engine::ProgressCategory;
    switch (c) {
        case P::Thinking:    return ApiProgressCategory::Thinking;
        case P::Content:     return ApiProgressCategory::Content;
        case P::Tool:        return ApiProgressCategory::Tool;
        case P::Compact:     return ApiProgressCategory::Compact;
        case P::Skill:       return ApiProgressCategory::Skill;
        case P::Persistence: return ApiProgressCategory::Persistence;
        case P::Warning:     return ApiProgressCategory::Warning;
    }
    return ApiProgressCategory::Content;
}

ApiToolCallStatus toApiToolCallStatus(agent_engine::ToolCallStatus s) {
    using T = agent_engine::ToolCallStatus;
    switch (s) {
        case T::Succeeded: return ApiToolCallStatus::Succeeded;
        case T::Failed:    return ApiToolCallStatus::Failed;
        case T::Cancelled: return ApiToolCallStatus::Cancelled;
    }
    return ApiToolCallStatus::Succeeded;
}

ApiPermissionLevel toApiPermissionLevel(agent_engine::PermissionLevel level) {
    using P = agent_engine::PermissionLevel;
    switch (level) {
        case P::SAFE:       return ApiPermissionLevel::Safe;
        case P::READ_WRITE: return ApiPermissionLevel::ReadWrite;
        case P::EXECUTION:  return ApiPermissionLevel::Execution;
        case P::NETWORK:    return ApiPermissionLevel::Network;
        case P::DANGEROUS:  return ApiPermissionLevel::Dangerous;
    }
    return ApiPermissionLevel::Safe;
}

agent_engine::PermissionLevel toInternalPermissionLevel(
    ApiPermissionLevel level) {
    using P = agent_engine::PermissionLevel;
    switch (level) {
        case ApiPermissionLevel::Safe:       return P::SAFE;
        case ApiPermissionLevel::ReadWrite:  return P::READ_WRITE;
        case ApiPermissionLevel::Execution:  return P::EXECUTION;
        case ApiPermissionLevel::Network:    return P::NETWORK;
        case ApiPermissionLevel::Dangerous:  return P::DANGEROUS;
    }
    return P::SAFE;
}

ApiErrorCode toApiErrorCode(agent_engine::ErrorCode c) {
    using E = agent_engine::ErrorCode;
    switch (c) {
        case E::InvalidConfiguration: return ApiErrorCode::Configuration;
        case E::MissingApiKey:        return ApiErrorCode::MissingApiKey;
        case E::Transport:            return ApiErrorCode::Transport;
        case E::Protocol:             return ApiErrorCode::InvalidWorkflow;
        case E::Cancelled:            return ApiErrorCode::Cancelled;
        case E::Stopped:              return ApiErrorCode::Stopped;
        // Busy / NotWaitingForUser / AgentNotFound / Tool have no direct public
        // representation; collapse them to Internal (they are not failure modes
        // that a Completed/Failed event would normally carry).
        case E::Busy:
        case E::NotWaitingForUser:
        case E::AgentNotFound:
        case E::Tool:
        default:
            return ApiErrorCode::Internal;
    }
}

// ============================================================================
// Event flattening: internal AgentEngineEvent (variant) -> flat ApiEvent
// ============================================================================
//
// ToolCall internal field names (tool_name / tool_input / tool_call_id) map to
// the public ApiToolCall shape (name / input / id). TokenUsage internal field
// names (prompt_tokens / completion_tokens / total_tokens) map to the public
// ApiTokenUsage shape (promptTokens / completionTokens / totalTokens).
ApiEvent toApiEvent(const agent_engine::AgentEngineEvent& ee) {
    ApiEvent out;
    out.agentId = ee.agentId;
    std::visit(Overloaded{
        [&](const agent_engine::AgentCreated&) {
            out.type = ApiEventType::Created;
        },
        [&](const agent_engine::AgentDestroyed&) {
            out.type = ApiEventType::Destroyed;
        },
        [&](const agent_engine::RequestStarted& s) {
            out.type = ApiEventType::Started;
            out.requestId = s.requestId;
            out.content = s.text;
        },
        [&](const agent_engine::RequestProgress& p) {
            out.type = ApiEventType::Progress;
            out.requestId = p.requestId;
            out.content = p.text;
            out.progressCategory = toApiProgressCategory(p.category);
            out.toolCallId = p.toolCallId;
            out.queryId = p.queryId;
        },
        [&](const agent_engine::UserQuestionAsked& q) {
            out.type = ApiEventType::Question;
            out.requestId = q.requestId;
            out.question.header = q.header;
            out.question.question = q.question;
            out.question.options.reserve(q.options.size());
            for (const auto& opt : q.options) {
                ApiQuestionOption o;
                o.label = opt.label;
                o.value = opt.value;
                o.description = opt.description;
                out.question.options.push_back(std::move(o));
            }
        },
        [&](const agent_engine::ToolPermissionRequested& p) {
            out.type = ApiEventType::Permission;
            out.requestId = p.requestId;
            out.permission.toolCall.id = p.toolCall.tool_call_id;
            out.permission.toolCall.name = p.toolCall.tool_name;
            out.permission.toolCall.input = p.toolCall.tool_input;
            out.permission.level = toApiPermissionLevel(p.level);
            out.permission.reason = p.reason;
        },
        [&](const agent_engine::ToolCallStarted& t) {
            out.type = ApiEventType::ToolStart;
            out.requestId = t.requestId;
            out.toolCall.id = t.toolCall.tool_call_id;
            out.toolCall.name = t.toolCall.tool_name;
            out.toolCall.input = t.toolCall.tool_input;
        },
        [&](const agent_engine::ToolCallCompleted& t) {
            out.type = ApiEventType::ToolEnd;
            out.requestId = t.requestId;
            out.toolCall.id = t.toolCall.tool_call_id;
            out.toolCall.name = t.toolCall.tool_name;
            out.toolCall.input = t.toolCall.tool_input;
            out.toolCall.result = t.result.dump();
            out.toolCall.status = toApiToolCallStatus(t.status);
            if (t.error) out.toolCall.errorMessage = t.error->message;
        },
        [&](const agent_engine::CancellationRequested& c) {
            out.type = ApiEventType::CancelRequested;
            out.requestId = c.requestId;
        },
        [&](const agent_engine::RequestCancelled& c) {
            out.type = ApiEventType::Cancelled;
            out.requestId = c.requestId;
        },
        [&](const agent_engine::RequestCompleted& c) {
            out.type = ApiEventType::Completed;
            out.requestId = c.requestId;
            out.content = c.content;
            out.usage.promptTokens = c.usage.prompt_tokens;
            out.usage.completionTokens = c.usage.completion_tokens;
            out.usage.totalTokens = c.usage.total_tokens;
        },
        [&](const agent_engine::RequestFailed& f) {
            out.type = ApiEventType::Failed;
            out.requestId = f.requestId;
            out.content = f.error.message;
            out.errorCode = toApiErrorCode(f.error.code);
            out.errorMessage = f.error.message;
        },
    }, ee.event);
    return out;
}

}  // namespace

// ============================================================================
// Impl
// ============================================================================
class AgentEngineApi::Impl {
public:
    Impl() {
        factory_ = std::make_shared<agent_engine::ProductionAgentFactory>();
        manager_ = std::make_unique<agent_engine::AgentEngine>(factory_);
    }

    ~Impl() {
        if (manager_) manager_->stop();
    }

    Impl(Impl&&) noexcept = default;
    Impl& operator=(Impl&&) noexcept = default;

    void stop() noexcept {
        if (stopped_) return;
        stopped_ = true;
        if (manager_) manager_->stop();
    }

    // ------------------------------------------------------------------------
    // createAgent — parse + validate config, inject credentials, delegate.
    // ------------------------------------------------------------------------
    ApiCreateResult createAgent(const std::string& configJson,
                                const Credentials& creds) {
        ApiCreateResult r;
        if (stopped_) {
            r.status = ApiCreateStatus::Stopped;
            r.errorMessage = "API stopped";
            return r;
        }

        // Parse config JSON -> AgentConfig (structural validation in fromJson).
        agent_engine::AgentConfig config;
        try {
            auto j = nlohmann::json::parse(configJson);
            auto parsed = agent_engine::AgentConfig::fromJson(j);
            if (!parsed.ok()) {
                r.status = ApiCreateStatus::ConfigurationError;
                r.errorMessage = parsed.error().message;
                return r;
            }
            config = std::move(parsed.value());
        } catch (const std::exception& e) {
            // JSON parse error or unexpected shape -> configuration error.
            r.status = ApiCreateStatus::ConfigurationError;
            r.errorMessage = e.what();
            return r;
        }

        // Cross-field validation.
        {
            auto v = config.validate();
            if (!v.ok()) {
                r.status = ApiCreateStatus::ConfigurationError;
                r.errorMessage = v.error().message;
                return r;
            }
        }

        // Inject provider credentials (kept out of behavior config). Empty
        // fields fall back to env + config inside the factory.
        agent_engine::Credentials internalCreds;
        internalCreds.apiKey = creds.apiKey;
        internalCreds.baseUrl = creds.baseUrl;
        internalCreds.model = creds.model;
        factory_->setCredentials(std::move(internalCreds));

        // Delegate to the internal engine.
        try {
            auto id = manager_->createAgent(config);
            r.status = ApiCreateStatus::Accepted;
            r.agentId = id;
            registrationClosed_ = true;
        } catch (const agent_engine::AgentWorkflowException& e) {
            using EC = agent_engine::ErrorCode;
            switch (e.code()) {
                case EC::MissingApiKey:
                    r.status = ApiCreateStatus::MissingApiKey; break;
                case EC::InvalidConfiguration:
                    r.status = ApiCreateStatus::ConfigurationError; break;
                default:
                    r.status = ApiCreateStatus::InternalError; break;
            }
            r.errorMessage = e.what();
        } catch (const std::exception& e) {
            r.status = ApiCreateStatus::InternalError;
            r.errorMessage = e.what();
        }
        return r;
    }

    ApiRegisterToolResult registerTool(ApiToolDefinition definition,
                                       ApiToolHandler handler) {
        ApiRegisterToolResult result;
        if (stopped_) {
            result.status = ApiRegisterToolStatus::Stopped;
            result.errorMessage = "API stopped";
            return result;
        }
        if (registrationClosed_) {
            result.status = ApiRegisterToolStatus::RegistrationClosed;
            result.errorMessage =
                "tools must be registered before the first agent is created";
            return result;
        }
        if (!handler) {
            result.status = ApiRegisterToolStatus::InvalidDefinition;
            result.errorMessage = "tool handler must not be empty";
            return result;
        }

        agent_engine::ExternalToolDefinition internalDefinition;
        internalDefinition.name = std::move(definition.name);
        internalDefinition.description = std::move(definition.description);
        internalDefinition.inputSchema = std::move(definition.inputSchema);
        internalDefinition.permission =
            toInternalPermissionLevel(definition.permission);
        internalDefinition.concurrencySafe = definition.concurrencySafe;
        internalDefinition.readOnly = definition.readOnly;

        auto error = factory_->registerExternalTool(
            std::move(internalDefinition),
            [h = std::move(handler)](
                const std::string& input,
                const agent_engine::ToolExecutionContext& context) {
                ApiToolContext apiContext;
                apiContext.requestId = context.request_id;
                apiContext.cancellationRequested =
                    context.isCancellationRequested();
                const auto apiResult = h(input, apiContext);
                agent_engine::ToolResult internalResult;
                internalResult.success = apiResult.success;
                internalResult.result = apiResult.resultJson;
                internalResult.error_message = apiResult.errorMessage;
                return internalResult;
            });
        if (!error.empty()) {
            result.status = ApiRegisterToolStatus::InvalidDefinition;
            result.errorMessage = std::move(error);
            return result;
        }
        result.status = ApiRegisterToolStatus::Accepted;
        return result;
    }

    ApiDestroyResult destroyAgent(const std::string& agentId) {
        ApiDestroyResult r;
        using DS = agent_engine::DestroyStatus;
        auto internal = manager_ ? manager_->destroyAgent(agentId)
                                 : agent_engine::DestroyResult{};
        switch (internal.status) {
            case DS::Accepted:      r.status = ApiDestroyStatus::Accepted; break;
            case DS::AgentNotFound: r.status = ApiDestroyStatus::AgentNotFound; break;
            case DS::Stopped:       r.status = ApiDestroyStatus::Stopped; break;
        }
        return r;
    }

    ApiSubmitResult submit(const std::string& agentId, const ApiUserRequest& request) {
        ApiSubmitResult r;
        using SS = agent_engine::SubmitStatus;
        auto internal = manager_
            ? manager_->submit(
                  agentId,
                  agent_engine::UserRequest{
                      request.text, request.systemPrompt, request.preloadSkills})
            : agent_engine::SubmitResult{};
        switch (internal.status) {
            case SS::Accepted:      r.status = ApiSubmitStatus::Accepted; break;
            case SS::Busy:          r.status = ApiSubmitStatus::Busy; break;
            case SS::Stopped:       r.status = ApiSubmitStatus::Stopped; break;
            case SS::AgentNotFound: r.status = ApiSubmitStatus::AgentNotFound; break;
        }
        return r;
    }

    ApiResumeResult resume(const std::string& agentId, const ApiUserAnswer& answer) {
        ApiResumeResult r;
        using RS = agent_engine::ResumeStatus;
        agent_engine::UserAnswer internalAnswer;
        internalAnswer.text = answer.text;
        internalAnswer.selectedValues = answer.selectedValues;
        auto internal = manager_ ? manager_->resume(agentId, std::move(internalAnswer))
                                 : agent_engine::ResumeResult{};
        switch (internal.status) {
            case RS::Accepted:          r.status = ApiResumeStatus::Accepted; break;
            case RS::NotWaitingForUser: r.status = ApiResumeStatus::NotWaitingForUser; break;
            case RS::AlreadyResolved:   r.status = ApiResumeStatus::AlreadyResolved; break;
            case RS::Cancelled:         r.status = ApiResumeStatus::Cancelled; break;
            case RS::Stopped:           r.status = ApiResumeStatus::Stopped; break;
            case RS::AgentNotFound:     r.status = ApiResumeStatus::AgentNotFound; break;
        }
        return r;
    }

    ApiCancelResult cancel(const std::string& agentId) {
        ApiCancelResult r;
        using CS = agent_engine::CancelStatus;
        auto internal = manager_ ? manager_->cancel(agentId)
                                 : agent_engine::CancelResult{};
        switch (internal.status) {
            case CS::Accepted:      r.status = ApiCancelStatus::Accepted; break;
            case CS::NotRunning:    r.status = ApiCancelStatus::NotRunning; break;
            case CS::Stopped:       r.status = ApiCancelStatus::Stopped; break;
            case CS::AgentNotFound: r.status = ApiCancelStatus::AgentNotFound; break;
        }
        return r;
    }

    // ------------------------------------------------------------------------
    // subscribe — wrap the user handler so it receives flat ApiEvents, and
    // swallow any exception it throws so a handler bug cannot kill the engine
    // worker thread. The internal subscription is kept alive inside the
    // returned ApiSubscription (captured by value).
    // ------------------------------------------------------------------------
    ApiSubscription subscribe(ApiEventHandler handler) {
        if (!manager_) {
            return ApiSubscription{ /* unsubscribe */ {} };
        }
        // Capture the handler by value inside the dispatch lambda; it lives as
        // long as the lambda, which lives as long as the internal subscription.
        auto internalSub = manager_->subscribe(
            [h = std::move(handler)](const agent_engine::AgentEngineEvent& ee) mutable {
                ApiEvent ev = toApiEvent(ee);
                try {
                    h(ev);
                } catch (...) {
                    // Swallow: a handler bug must not propagate onto the
                    // engine's dispatch thread.
                }
            });
        // ApiSubscription has a single member (unsubscribe), so aggregate-init
        // positionally (designated initializers require /std:c++20).
        return ApiSubscription{
            [sub = std::move(internalSub)]() mutable { sub.unsubscribe(); }
        };
    }

    std::shared_ptr<agent_engine::ProductionAgentFactory> factory_;
    std::unique_ptr<agent_engine::AgentEngine> manager_;
    bool stopped_ = false;
    bool registrationClosed_ = false;
};

// ============================================================================
// Ctor / Dtor / move
// ============================================================================
AgentEngineApi::AgentEngineApi() : impl_(std::make_unique<Impl>()) {}

AgentEngineApi::~AgentEngineApi() noexcept {
    if (impl_) impl_->stop();
}

AgentEngineApi::AgentEngineApi(AgentEngineApi&&) noexcept = default;
AgentEngineApi& AgentEngineApi::operator=(AgentEngineApi&&) noexcept = default;

// ============================================================================
// Forwarding methods
// ============================================================================
ApiCreateResult
AgentEngineApi::createAgent(const std::string& configJson, const Credentials& creds) {
    return impl_->createAgent(configJson, creds);
}

ApiRegisterToolResult AgentEngineApi::registerTool(
    ApiToolDefinition definition, ApiToolHandler handler) {
    return impl_->registerTool(std::move(definition), std::move(handler));
}

ApiDestroyResult
AgentEngineApi::destroyAgent(const std::string& agentId) {
    return impl_->destroyAgent(agentId);
}

ApiSubmitResult
AgentEngineApi::submit(const std::string& agentId, const ApiUserRequest& request) {
    return impl_->submit(agentId, request);
}

ApiResumeResult
AgentEngineApi::resume(const std::string& agentId, const ApiUserAnswer& answer) {
    return impl_->resume(agentId, answer);
}

ApiCancelResult
AgentEngineApi::cancel(const std::string& agentId) {
    return impl_->cancel(agentId);
}

ApiSubscription
AgentEngineApi::subscribe(ApiEventHandler handler) {
    return impl_->subscribe(std::move(handler));
}

void AgentEngineApi::stop() noexcept {
    if (impl_) impl_->stop();
}

}  // namespace agent_engine::api
