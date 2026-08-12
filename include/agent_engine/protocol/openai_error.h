#ifndef AGENT_WORKFLOW_PROTOCOL_OPENAI_ERROR_H
#define AGENT_WORKFLOW_PROTOCOL_OPENAI_ERROR_H

#include <string>

namespace agent_engine {

// ============================================================================
// OpenAIError
// ============================================================================
//
// Mirrors the `error` object returned by OpenAI-compatible chat completion
// endpoints. A typical error body looks like:
//
//   {
//     "error": {
//       "message": "You exceeded your current quota...",
//       "type": "insufficient_quota",
//       "param": null,
//       "code": "insufficient_quota"
//     }
//   }
//
// `httpStatus` is the HTTP response code (e.g. 401, 429) captured separately,
// since the API error object itself does not carry it.
struct OpenAIError {
    std::string message;   // Human-readable error message.
    std::string type;      // Machine-readable error type (e.g. "invalid_request_error").
    std::string param;     // Offending parameter name, or empty if null.
    std::string code;      // Machine-readable error code (e.g. "insufficient_quota").
    int httpStatus = 0;    // HTTP status code from the response.

    bool empty() const noexcept {
        return message.empty() && type.empty() && code.empty() && httpStatus == 0;
    }
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_PROTOCOL_OPENAI_ERROR_H
