#ifndef AGENT_WORKFLOW_PROTOCOL_HTTP_CLIENT_H
#define AGENT_WORKFLOW_PROTOCOL_HTTP_CLIENT_H

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

#include "agent_engine/protocol/result.h"

namespace agent_engine {

// ============================================================================
// HttpRequest
// ============================================================================
//
// A POST request description consumed by IHttpClient implementations. Headers
// are stored as a std::map so callers can look up specific headers by key
// (e.g. `headers.at("Authorization")`). The transport layer fills in the
// Authorization and Content-Type headers.
struct HttpRequest {
    std::string url;                                       // Fully-qualified URL.
    std::map<std::string, std::string> headers;            // Request headers.
    std::string body;                                      // Request body (JSON).
    int timeoutMs = 60000;                                 // Per-request timeout.
    std::function<bool()> isCancelled;
};

// ============================================================================
// HttpResponse
// ============================================================================
//
// The response returned by IHttpClient::post. Header keys are lowercased on
// receipt so callers can look them up case-insensitively (e.g.
// `headers.at("retry-after")`, `headers.at("x-request-id")`). `requestId`
// carries the value of the OpenAI `x-request-id` response header.
struct HttpResponse {
    int status = 0;                                        // HTTP status code.
    std::map<std::string, std::string> headers;            // Lowercased header keys.
    std::string body;                                      // Response body.
    std::string requestId;                                 // x-request-id header value.
};

// ============================================================================
// IHttpClient
// ============================================================================
//
// Injectable HTTP transport abstraction. The default production implementation
// is CurlHttpClient; tests/fakes substitute their own. The interface is
// intentionally minimal: a single POST method returning Result<HttpResponse>.
class IHttpClient {
public:
    using StreamCallback = std::function<bool(std::string_view)>;

    virtual ~IHttpClient() = default;

    // Perform an HTTP POST. On a transport-level failure (e.g. curl error),
    // returns a failed Result carrying an AgentError with
    // ErrorCode::Transport and retryable=true. On HTTP success (regardless of
    // status code), returns a successful Result carrying the HttpResponse;
    // the caller is responsible for inspecting the status code.
    virtual Result<HttpResponse> post(const HttpRequest& request) = 0;

    // Stream response bytes as they arrive. Returning false from the callback
    // aborts the transfer. Implementations that do not provide native
    // streaming retain source compatibility through this buffered fallback.
    virtual Result<HttpResponse> postStream(const HttpRequest& request,
                                            StreamCallback callback) {
        auto response = post(request);
        if (response.ok() && callback &&
            !callback(response.value().body)) {
            return Result<HttpResponse>::failure(
                AgentError(ErrorCode::Cancelled, "stream callback aborted", false));
        }
        return response;
    }
};

// ============================================================================
// IRetrySleeper
// ============================================================================
//
// Injectable sleep abstraction used by the retry loop. The default production
// implementation (StdRetrySleeper) calls std::this_thread::sleep_for; tests
// substitute a no-op or recording sleeper for determinism.
class IRetrySleeper {
public:
    virtual ~IRetrySleeper() = default;
    virtual void sleepFor(std::chrono::milliseconds delay) = 0;
};

// ============================================================================
// StdRetrySleeper
// ============================================================================
//
// Production retry sleeper backed by std::this_thread::sleep_for.
class StdRetrySleeper : public IRetrySleeper {
public:
    void sleepFor(std::chrono::milliseconds delay) override;
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_PROTOCOL_HTTP_CLIENT_H
