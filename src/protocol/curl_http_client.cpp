#include "agent_engine/protocol/curl_http_client.h"

#include <curl/curl.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <thread>

namespace agent_engine {

namespace {

// Lowercase an ASCII string in place. Used to normalize received header keys
// so callers can look them up case-insensitively.
std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return s;
}

// Per-transfer state for the curl write/header callbacks. A pointer to one
// of these is passed as the userdata argument to CURLOPT_WRITEFUNCTION and
// CURLOPT_HEADERFUNCTION.
struct TransferState {
    std::string body;                                  // accumulated response body
    std::map<std::string, std::string> headers;        // lowercased header map
    std::string requestId;                             // x-request-id value
    IHttpClient::StreamCallback streamCallback;
    bool callbackAborted = false;
};

int progressCallback(void* userdata, curl_off_t, curl_off_t,
                     curl_off_t, curl_off_t) {
    auto* request = static_cast<const HttpRequest*>(userdata);
    return request != nullptr && request->isCancelled &&
                   request->isCancelled()
        ? 1
        : 0;
}

// Write callback for the response body. Appends `size * nmemb` bytes from
// `contents` to TransferState::body. Always returns the byte count consumed
// so curl does not treat the transfer as failed.
size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    if (userdata == nullptr) return size * nmemb;
    auto* state = static_cast<TransferState*>(userdata);
    const size_t total = size * nmemb;
    state->body.append(ptr, total);
    if (state->streamCallback &&
        !state->streamCallback(std::string_view(ptr, total))) {
        state->callbackAborted = true;
        return 0;
    }
    return total;
}

// Header callback. curl invokes this once per response header line, including
// the status line (e.g. "HTTP/1.1 200 OK"). We split on the first ':' to
// extract key/value, lowercasing the key; we ignore the status line and any
// continuation/empty lines. When the key is "x-request-id", we additionally
// stash the value into TransferState::requestId.
size_t headerCallback(char* ptr, size_t size, size_t nmemb, void* userdata) {
    const size_t total = size * nmemb;
    if (userdata == nullptr) return total;

    auto* state = static_cast<TransferState*>(userdata);
    std::string line(ptr, total);

    // Trim trailing CRLF.
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) {
        line.pop_back();
    }
    if (line.empty()) return total;

    // Status line (e.g. "HTTP/1.1 200 OK") and continuation lines have no ':'.
    const size_t colon = line.find(':');
    if (colon == std::string::npos) return total;

    std::string key = toLower(line.substr(0, colon));
    // Trim leading whitespace from value.
    size_t valueStart = colon + 1;
    while (valueStart < line.size() && (line[valueStart] == ' ' || line[valueStart] == '\t')) {
        ++valueStart;
    }
    std::string value = line.substr(valueStart);

    // Only record the first occurrence of a header; later duplicates are rare
    // and we want the canonical value.
    if (state->headers.find(key) == state->headers.end()) {
        state->headers.emplace(key, value);
    }

    // Convenience: surface x-request-id on the response struct.
    if (key == "x-request-id" && state->requestId.empty()) {
        state->requestId = value;
    }

    return total;
}

}  // namespace

// ----------------------------------------------------------------------------
// CurlHttpClient::post
// ----------------------------------------------------------------------------
namespace {

Result<HttpResponse> performPost(const HttpRequest& request,
                                 IHttpClient::StreamCallback callback) {
    if (request.isCancelled && request.isCancelled()) {
        return Result<HttpResponse>::failure(
            AgentError(ErrorCode::Cancelled, "request cancelled", false));
    }
    TransferState state;
    state.streamCallback = std::move(callback);

    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        return Result<HttpResponse>::failure(
            AgentError(ErrorCode::Transport, "curl_easy_init failed", true));
    }

    // Build the request header slist from request.headers. Each entry becomes
    // "<key>: <value>". The Authorization header value is placed verbatim —
    // it never appears in logs, errors, or exceptions.
    struct curl_slist* headerList = nullptr;
    for (const auto& kv : request.headers) {
        std::string entry = kv.first + ": " + kv.second;
        headerList = curl_slist_append(headerList, entry.c_str());
    }

    HttpResponse resp;
    CURLcode res = CURLE_OK;

    // Scope the setup so cleanup is localized.
    do {
        if (curl_easy_setopt(curl, CURLOPT_URL, request.url.c_str()) != CURLE_OK) break;
        if (curl_easy_setopt(curl, CURLOPT_POST, 1L) != CURLE_OK) break;
        if (!request.body.empty()) {
            if (curl_easy_setopt(curl, CURLOPT_POSTFIELDS, request.body.c_str()) != CURLE_OK) break;
            if (curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
                                 static_cast<long>(request.body.size())) != CURLE_OK) break;
        } else {
            if (curl_easy_setopt(curl, CURLOPT_POSTFIELDS, "") != CURLE_OK) break;
        }
        if (headerList != nullptr) {
            if (curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList) != CURLE_OK) break;
        }
        if (curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS,
                             static_cast<long>(request.timeoutMs)) != CURLE_OK) break;
        if (curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &writeCallback) != CURLE_OK) break;
        if (curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state) != CURLE_OK) break;
        if (curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, &headerCallback) != CURLE_OK) break;
        if (curl_easy_setopt(curl, CURLOPT_HEADERDATA, &state) != CURLE_OK) break;
        if (curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L) != CURLE_OK) break;
        if (curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION,
                             &progressCallback) != CURLE_OK) break;
        if (curl_easy_setopt(curl, CURLOPT_XFERINFODATA,
                             &request) != CURLE_OK) break;

        res = curl_easy_perform(curl);
    } while (false);

    curl_slist_free_all(headerList);

    if (res != CURLE_OK) {
        curl_easy_cleanup(curl);
        if (state.callbackAborted) {
            return Result<HttpResponse>::failure(
                AgentError(ErrorCode::Cancelled, "stream callback aborted", false));
        }
        if (res == CURLE_ABORTED_BY_CALLBACK &&
            request.isCancelled && request.isCancelled()) {
            return Result<HttpResponse>::failure(
                AgentError(ErrorCode::Cancelled, "request cancelled", false));
        }
        return Result<HttpResponse>::failure(
            AgentError(ErrorCode::Transport, curl_easy_strerror(res), true));
    }

    long responseCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);
    curl_easy_cleanup(curl);

    resp.status = static_cast<int>(responseCode);
    resp.headers = std::move(state.headers);
    resp.body = std::move(state.body);
    resp.requestId = std::move(state.requestId);

    return Result<HttpResponse>::success(std::move(resp));
}

}  // namespace

Result<HttpResponse> CurlHttpClient::post(const HttpRequest& request) {
    return performPost(request, {});
}

Result<HttpResponse> CurlHttpClient::postStream(
    const HttpRequest& request, StreamCallback callback) {
    return performPost(request, std::move(callback));
}

// ----------------------------------------------------------------------------
// StdRetrySleeper
// ----------------------------------------------------------------------------
void StdRetrySleeper::sleepFor(std::chrono::milliseconds delay) {
    if (delay.count() > 0) {
        std::this_thread::sleep_for(delay);
    }
}

}  // namespace agent_engine
