#ifndef AGENT_WORKFLOW_PROTOCOL_RESULT_H
#define AGENT_WORKFLOW_PROTOCOL_RESULT_H

#include <stdexcept>
#include <string>
#include <variant>

namespace agent_engine {

// ============================================================================
// ErrorCode
// ============================================================================
//
// Categorical error codes used across the agent workflow runtime. Each
// AgentError carries one of these codes so callers can branch on failure
// category without parsing message strings.
enum class ErrorCode {
    InvalidConfiguration,  // Missing or malformed configuration (e.g. no model).
    MissingApiKey,         // OPENAI_API_KEY env var not set / empty.
    Busy,                  // Agent is already processing a request.
    NotWaitingForUser,     // User response received but agent is not waiting.
    AgentNotFound,         // Referenced agent does not exist.
    Transport,             // HTTP/network level failure (curl error).
    Protocol,              // OpenAI API returned an error or malformed body.
    Tool,                  // Tool execution raised an error.
    Cancelled,             // Operation was cancelled by the caller.
    Stopped                // Workflow was stopped (session ended).
};

// ============================================================================
// AgentError
// ============================================================================
//
// Describes a recoverable failure produced by the workflow runtime. The
// `message` is human-readable; `code` enables programmatic handling. Optional
// `details` carries structured extra context (e.g. HTTP status, API body).
// `retryable` signals whether the caller may attempt the operation again
// (e.g. a transient HTTP 5xx), `httpStatus` carries the HTTP response code
// when the error originated from an HTTP call (0 = not applicable), and
// `requestId` echoes the OpenAI `x-request-id` response header for support
// triage.
struct AgentError {
    ErrorCode code = ErrorCode::InvalidConfiguration;
    std::string message;
    std::string details;            // optional structured context (backward compat)
    bool retryable = false;         // NEW: caller may retry the operation
    int httpStatus = 0;             // NEW: HTTP status code (0 = not applicable)
    std::string requestId;          // NEW: OpenAI x-request-id header value

    AgentError() = default;

    // 2-arg path: code + message (details/retryable/etc. left defaulted).
    AgentError(ErrorCode c, std::string msg) : code(c), message(std::move(msg)) {}

    // 3-arg (code, message, details) — preserved for existing callers that
    // pass a structured-context string as the third argument.
    AgentError(ErrorCode c, std::string msg, std::string detail)
        : code(c), message(std::move(msg)), details(std::move(detail)) {}

    // Richer path used by the HTTP/transport layer: (code, message, retryable,
    // httpStatus, requestId). Kept distinct from the 3-arg string-details
    // overload above because the third parameter here is bool, not string.
    AgentError(ErrorCode c, std::string msg, bool retryableArg, int httpStatusArg = 0,
               std::string requestIdArg = {})
        : code(c),
          message(std::move(msg)),
          retryable(retryableArg),
          httpStatus(httpStatusArg),
          requestId(std::move(requestIdArg)) {}
};

// ============================================================================
// AgentWorkflowException
// ============================================================================
//
// Thrown when a non-recoverable invariant is violated (e.g. misuse of the
// API that indicates a programming error rather than a runtime failure).
// Recoverable failures flow through Result<T> instead.
class AgentWorkflowException : public std::runtime_error {
public:
    explicit AgentWorkflowException(const std::string& msg)
        : std::runtime_error(msg) {}

    AgentWorkflowException(const std::string& msg, ErrorCode code)
        : std::runtime_error(msg), m_code(code) {}

    ErrorCode code() const noexcept { return m_code; }

private:
    ErrorCode m_code = ErrorCode::InvalidConfiguration;
};

// ============================================================================
// Result<T>
// ============================================================================
//
// A value-or-error type. Use `Result::success(value)` or
// `Result::failure(AgentError)` to construct. Check `ok()` before calling
// `value()`; call `error()` only when `ok()` is false. Calling the wrong
// accessor throws std::bad_variant_access.
template <typename T>
class Result {
public:
    // Construct a successful result carrying `value`.
    static Result success(T value) { return Result(std::move(value)); }

    // Construct a failed result carrying `error`.
    static Result failure(AgentError error) { return Result(std::move(error)); }

    // True when the result carries a value.
    bool ok() const noexcept { return std::holds_alternative<T>(m_data); }

    // Access the carried value. Valid only when ok() is true.
    const T& value() const { return std::get<T>(m_data); }
    T& value() { return std::get<T>(m_data); }

    // Access the carried error. Valid only when ok() is false.
    const AgentError& error() const { return std::get<AgentError>(m_data); }

private:
    // Value constructor (private — use Result::success).
    explicit Result(T value) : m_data(std::move(value)) {}

    // Error constructor (private — use Result::failure).
    explicit Result(AgentError error) : m_data(std::move(error)) {}

    std::variant<T, AgentError> m_data;
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_PROTOCOL_RESULT_H
