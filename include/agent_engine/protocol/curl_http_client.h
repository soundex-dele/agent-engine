#ifndef AGENT_WORKFLOW_PROTOCOL_CURL_HTTP_CLIENT_H
#define AGENT_WORKFLOW_PROTOCOL_CURL_HTTP_CLIENT_H

#include "agent_engine/protocol/http_client.h"

namespace agent_engine {

// ============================================================================
// CurlHttpClient
// ============================================================================
//
// IHttpClient implementation backed by the libcurl easy interface. A fresh
// easy handle is created per request (simple and safe for v1). Response
// headers are captured with lowercased keys so callers can look them up
// case-insensitively; `x-request-id` is propagated to HttpResponse::requestId.
//
// On a curl-level failure, post() returns a failed Result carrying
// AgentError{ErrorCode::Transport, <curl message>, retryable=true}. On HTTP
// success (any status code), post() returns a successful Result carrying the
// HttpResponse; the caller inspects `status` to decide further handling.
class CurlHttpClient : public IHttpClient {
public:
    CurlHttpClient() = default;
    ~CurlHttpClient() override = default;

    Result<HttpResponse> post(const HttpRequest& request) override;
    Result<HttpResponse> postStream(const HttpRequest& request,
                                    StreamCallback callback) override;
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_PROTOCOL_CURL_HTTP_CLIENT_H
