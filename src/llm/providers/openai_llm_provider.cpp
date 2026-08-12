#include "agent_engine/llm/providers/openai_llm_provider.h"

#include <chrono>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent_engine/protocol/chat_completion_codec.h"  // ChatCompletionRequest/Response/Codec
#include "agent_engine/protocol/curl_http_client.h"       // CurlHttpClient
#include "agent_engine/protocol/openai_error.h"
#include "agent_engine/protocol/result.h"                 // AgentError, ErrorCode
#include "utils/logger.h"

namespace agent_engine {

namespace {

// Capped exponential backoff base and cap (milliseconds). The delay grows as
// base * 2^attempt and is clamped to capMs. No randomness is introduced so the
// sequence is deterministic (the jitter is effectively `attempt`).
constexpr int kRetryBaseMs = 200;
constexpr int kRetryCapMs = 8000;

}  // namespace

// ----------------------------------------------------------------------------
// Constructors
// ----------------------------------------------------------------------------
OpenAILlmProvider::OpenAILlmProvider(LLMProvider::Config config,
                                     std::shared_ptr<IHttpClient> http,
                                     IRetrySleeper& sleeper)
    : m_http(std::move(http)), m_sleeper(sleeper) {
    updateConfig(config);
    m_apiKey = config.api_key;
    m_timeoutMs = config.timeout_seconds * 1000;
    m_maxRetries = 2;  // matches the former AgentConfig.maxRetries default
}

OpenAILlmProvider::OpenAILlmProvider(LLMProvider::Config config)
    : m_http(std::make_shared<CurlHttpClient>()),
      m_sleeper(m_defaultSleeper) {
    updateConfig(config);
    m_apiKey = config.api_key;
    m_timeoutMs = config.timeout_seconds * 1000;
    m_maxRetries = 2;
}

// ----------------------------------------------------------------------------
// OpenAILlmProvider::endpointUrl
// ----------------------------------------------------------------------------
std::string OpenAILlmProvider::endpointUrl() const {
    // base_url is the API base (e.g. "https://api.openai.com/v1"); the chat
    // completions endpoint is base_url + "/chat/completions". Default to the
    // public OpenAI base when none is configured. Strip trailing slashes so a
    // base like "https://api.openai.com/v1/" does not yield a "//chat" segment.
    std::string base = m_config.base_url.empty() ? kOpenAIDefaultBaseUrl
                                                 : m_config.base_url;
    while (!base.empty() && base.back() == '/') {
        base.pop_back();
    }
    base += "/chat/completions";
    return base;
}

// ----------------------------------------------------------------------------
// OpenAILlmProvider::completeAndMap
// ----------------------------------------------------------------------------
OpenAILlmProvider::Response OpenAILlmProvider::completeAndMap(
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools,
    const RequestContext& context) {
    const std::string endpoint = endpointUrl();
    LOG_INFO("AgentEngine", "[OpenAILlmProvider] completeAndMap: endpoint='"
                               << endpoint << "' (base_url='"
                               << (m_config.base_url.empty() ? "<default>"
                                                             : m_config.base_url)
                               << "'), model='" << m_config.model
                               << "', messages=" << messages.size()
                               << ", tools=" << tools.size() << ", system="
                               << (system.empty() ? "absent" : "present (")
                               << (system.empty() ? 0 : system.size())
                               << " bytes), max_retries=" << m_maxRetries);
    // Build the ChatCompletionRequest from claw-shaped inputs (the request DTO
    // holds claw types directly, no adapter).
    ChatCompletionRequest request;
    request.model = m_config.model;
    request.maxCompletionTokens = m_config.max_tokens;
    request.parallelToolCalls = false;
    if (!system.empty()) {
        request.messages.emplace_back(MessageRole::SYSTEM, system);
    }
    request.messages.insert(request.messages.end(), messages.begin(),
                            messages.end());
    request.tools = tools;

    // The caller is responsible for reading OPENAI_API_KEY; an empty key here
    // is a hard failure that must not be retried.
    if (m_apiKey.empty()) {
        LOG_ERROR("AgentEngine", "[OpenAILlmProvider] completeAndMap: OPENAI_API_KEY not set, aborting (not retryable)");
        Response response;
        response.success = false;
        response.error_message =
            AgentError(ErrorCode::MissingApiKey, "OPENAI_API_KEY not set", false)
                .message;
        return response;
    }

    HttpRequest httpRequest;
    httpRequest.url = endpoint;
    // The Authorization value is never logged or surfaced in errors.
    httpRequest.headers = {{"Authorization", "Bearer " + m_apiKey},
                            {"Content-Type", "application/json"}};
    nlohmann::json requestJson = ChatCompletionCodec::encodeRequest(request);
    httpRequest.body = requestJson.dump();
    // Pretty-print the outgoing request JSON (2-space indent). The compact form
    // is what goes on the wire (httpRequest.body); the formatted form is for
    // the log only.
    LOG_INFO("AgentEngine", "[OpenAILlmProvider] request JSON:\n"
                              << requestJson.dump(2));
    httpRequest.timeoutMs = m_timeoutMs;
    httpRequest.isCancelled = context.is_cancelled;

    for (int attempt = 0; attempt <= m_maxRetries; ++attempt) {
        LOG_DEBUG("AgentEngine", "[OpenAILlmProvider] completeAndMap: attempt "
                                     << attempt << "/" << m_maxRetries
                                     << " -> POST " << endpoint);
        if (context.isCancellationRequested()) {
            LOG_INFO("AgentEngine", "[OpenAILlmProvider] completeAndMap: request cancelled before attempt "
                                         << attempt);
            Response r;
            r.success = false;
            r.error_message = "request cancelled";
            return r;
        }
        auto response = m_http->post(httpRequest);
        if (!response.ok()) {
            // Transport-level failure: return the curl/transport error
            // directly (it already carries retryable=true).
            LOG_ERROR("AgentEngine", "[OpenAILlmProvider] completeAndMap: transport failure on attempt "
                                         << attempt << ": " << response.error().message);
            Response r;
            r.success = false;
            r.error_message = response.error().message;
            return r;
        }

        LOG_DEBUG("AgentEngine", "[OpenAILlmProvider] completeAndMap: attempt "
                                     << attempt << " HTTP status "
                                     << response.value().status);
        // Pretty-print the returned JSON for every response (success body or
        // error body). A non-JSON body (empty / HTML error page) falls back to
        // the raw string.
        try {
            LOG_INFO("AgentEngine", "[OpenAILlmProvider] response JSON (HTTP "
                                         << response.value().status << "):\n"
                                         << nlohmann::json::parse(response.value().body).dump(2));
        } catch (const std::exception&) {
            LOG_INFO("AgentEngine", "[OpenAILlmProvider] response body (HTTP "
                                         << response.value().status
                                         << ", non-JSON): " << response.value().body);
        }
        if (response.value().status == 200) {
            try {
                auto decoded = ChatCompletionCodec::decodeResponse(
                    nlohmann::json::parse(response.value().body));
                if (!decoded.ok()) {
                    LOG_ERROR("AgentEngine", "[OpenAILlmProvider] completeAndMap: decode failed on attempt "
                                                 << attempt << ": " << decoded.error().message);
                    Response r;
                    r.success = false;
                    r.error_message = decoded.error().message;
                    return r;
                }
                // Map the ChatCompletionResponse -> LLMProvider::Response.
                const auto& value = decoded.value();
                Response r;
                r.success = true;
                r.content = value.assistantContent();
                r.model = m_config.model;
                r.finish_reason = value.finishReason;
                r.token_usage = value.usage;
                r.tool_calls.reserve(value.messages.size());
                for (const auto& m : value.messages) {
                    if (m.role == MessageRole::ASSISTANT && !m.tool_name.empty()) {
                        r.tool_calls.push_back(
                            ToolCall{m.tool_name, m.tool_input, m.tool_call_id});
                    }
                }
                LOG_INFO("AgentEngine", "[OpenAILlmProvider] completeAndMap: success on attempt "
                                             << attempt << " (finish='"
                                             << r.finish_reason << "', content="
                                             << r.content.size() << " bytes, tool_calls="
                                             << r.tool_calls.size()
                                             << ", usage p/c/t=" << r.token_usage.prompt_tokens
                                             << "/" << r.token_usage.completion_tokens
                                             << "/" << r.token_usage.total_tokens << ")");
                return r;
            } catch (const nlohmann::json::exception& error) {
                // Parse failure is NOT retryable.
                LOG_ERROR("AgentEngine", "[OpenAILlmProvider] completeAndMap: JSON parse failure on attempt "
                                             << attempt << " (status "
                                             << response.value().status
                                             << ", not retryable): " << error.what());
                Response r;
                r.success = false;
                r.error_message =
                    AgentError(ErrorCode::Protocol, error.what(), false,
                               response.value().status,
                               response.value().requestId).message;
                return r;
            }
        }

        // Non-200: decode the OpenAI error body and decide on retryability.
        auto error = decodeOpenAIError(response.value());
        if (!isRetryableStatus(response.value().status) ||
            attempt == m_maxRetries) {
            LOG_ERROR("AgentEngine", "[OpenAILlmProvider] completeAndMap: non-200 (status "
                                         << response.value().status
                                         << ") not retried: " << error.message);
            Response r;
            r.success = false;
            r.error_message = error.message;
            return r;
        }
        auto delay = retryDelay(response.value(), attempt);
        LOG_WARN("AgentEngine", "[OpenAILlmProvider] completeAndMap: non-200 (status "
                                    << response.value().status
                                    << ") retryable, sleeping " << delay.count()
                                    << "ms before next attempt: " << error.message);
        m_sleeper.sleepFor(delay);
    }

    // Defensive: the loop above returns on every path, but the compiler needs
    // a fallthrough return.
    LOG_ERROR("AgentEngine", "[OpenAILlmProvider] completeAndMap: retry loop exhausted (unreachable)");
    Response r;
    r.success = false;
    r.error_message =
        AgentError(ErrorCode::Transport, "retry loop exhausted", false).message;
    return r;
}

// ----------------------------------------------------------------------------
// OpenAILlmProvider::chat / chatStream
// ----------------------------------------------------------------------------
OpenAILlmProvider::Response OpenAILlmProvider::chat(
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools) {
    return completeAndMap(messages, system, tools, RequestContext{});
}

OpenAILlmProvider::Response OpenAILlmProvider::chatWithContext(
    const std::vector<Message>& messages,
    const std::string& system,
    const std::vector<ToolDefinition>& tools,
    const RequestContext& context) {
    return completeAndMap(messages, system, tools, context);
}

OpenAILlmProvider::Response OpenAILlmProvider::chatStream(
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::string& system,
    const std::vector<ToolDefinition>& tools) {
    // The OpenAI endpoint is non-streaming here; synthesize a deterministic
    // single content chunk followed by a done chunk from the full Response.
    LOG_INFO("AgentEngine", "[OpenAILlmProvider] chatStream: synthesizing stream from a single non-streaming call ("
                               << messages.size() << " message(s), " << tools.size()
                               << " tool(s))");
    auto response = chat(messages, system, tools);
    if (callback) {
        StreamChunk contentChunk;
        contentChunk.content = response.content;
        contentChunk.model = response.model;
        contentChunk.is_done = false;
        contentChunk.success = response.success;
        contentChunk.error_message = response.error_message;
        callback(contentChunk);

        StreamChunk doneChunk;
        doneChunk.is_done = true;
        doneChunk.finish_reason = response.finish_reason;
        doneChunk.token_usage = response.token_usage;
        doneChunk.success = response.success;
        doneChunk.error_message = response.error_message;
        callback(doneChunk);
    }
    return response;
}

OpenAILlmProvider::Response OpenAILlmProvider::chatStreamWithContext(
    const std::vector<Message>& messages,
    StreamCallback callback,
    const std::string& system,
    const std::vector<ToolDefinition>& tools,
    const RequestContext& context) {
    LOG_INFO("AgentEngine", "[OpenAILlmProvider] chatStreamWithContext: synthesizing stream with context (request_id="
                               << context.request_id << ", " << messages.size()
                               << " message(s), " << tools.size() << " tool(s))");
    auto response = chatWithContext(messages, system, tools, context);
    if (callback && !context.isCancellationRequested()) {
        StreamChunk contentChunk;
        contentChunk.content = response.content;
        contentChunk.model = response.model;
        contentChunk.is_done = false;
        contentChunk.success = response.success;
        contentChunk.error_message = response.error_message;
        callback(contentChunk);

        StreamChunk doneChunk;
        doneChunk.is_done = true;
        doneChunk.finish_reason = response.finish_reason;
        doneChunk.token_usage = response.token_usage;
        doneChunk.success = response.success;
        doneChunk.error_message = response.error_message;
        callback(doneChunk);
    }
    return response;
}

// ----------------------------------------------------------------------------
// OpenAILlmProvider::isRetryableStatus
// ----------------------------------------------------------------------------
bool OpenAILlmProvider::isRetryableStatus(int status) {
    return status == 408 || status == 409 || status == 429 || status >= 500;
}

// ----------------------------------------------------------------------------
// OpenAILlmProvider::retryDelay
// ----------------------------------------------------------------------------
std::chrono::milliseconds OpenAILlmProvider::retryDelay(
    const HttpResponse& response, int attempt) {
    // Honor a valid integer Retry-After header (seconds). Header keys in
    // HttpResponse are lowercased by CurlHttpClient.
    auto it = response.headers.find("retry-after");
    if (it != response.headers.end()) {
        try {
            int seconds = std::stoi(it->second);
            if (seconds >= 0) {
                int ms = seconds * 1000;
                if (ms > kRetryCapMs) ms = kRetryCapMs;
                return std::chrono::milliseconds(ms);
            }
        } catch (const std::exception&) {
            // Not a valid integer; fall through to exponential backoff.
        }
    }

    // Capped exponential backoff: base * 2^attempt, clamped to cap.
    // Guard against shift overflow for large attempt counts.
    int shift = attempt;
    if (shift > 15) shift = 15;  // 2^15 * 200ms = ~6.5s, below the cap anyway
    long delay = static_cast<long>(kRetryBaseMs) << shift;
    if (delay > kRetryCapMs) delay = kRetryCapMs;
    return std::chrono::milliseconds(delay);
}

// ----------------------------------------------------------------------------
// OpenAILlmProvider::decodeOpenAIError
// ----------------------------------------------------------------------------
AgentError OpenAILlmProvider::decodeOpenAIError(const HttpResponse& response) {
    const int status = response.status;
    const bool retryable = isRetryableStatus(status);

    // Choose the error code per status: 401 -> MissingApiKey, others -> Protocol.
    ErrorCode code = (status == 401) ? ErrorCode::MissingApiKey
                                     : ErrorCode::Protocol;

    // Best-effort: extract a human-readable message from the OpenAI error
    // body. The shape is {"error": {"message": "...", ...}}. Any parse
    // failure falls back to a generic "HTTP <status>" message.
    std::string message = "HTTP " + std::to_string(status);
    try {
        auto body = nlohmann::json::parse(response.body);
        if (body.is_object() && body.contains("error") &&
            body["error"].is_object() && body["error"].contains("message") &&
            body["error"]["message"].is_string()) {
            message = body["error"]["message"].get<std::string>();
        }
    } catch (const std::exception&) {
        // Keep the generic message.
    }

    return AgentError(code, std::move(message), retryable, status,
                      response.requestId);
}

}  // namespace agent_engine
