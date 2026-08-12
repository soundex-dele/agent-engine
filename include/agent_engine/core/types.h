#ifndef AGENT_ENGINE_CORE_TYPES_H
#define AGENT_ENGINE_CORE_TYPES_H

#include <string>
#include <vector>
#include <chrono>
#include <functional>
#include <memory>
#include <any>
#include <mutex>
#include <condition_variable>
#include <stdexcept>
#include <optional>
#include <variant>
#include <sstream>
#include <map>
#include <unordered_map>
#include <nlohmann/json.hpp>

// Windows defines ERROR as a macro which conflicts with StepType::ERROR
#ifdef _WIN32
#ifdef ERROR
#undef ERROR
#endif
#endif

namespace agent_engine {

using json = nlohmann::json;

// ============================================================================
// Permission Denial Tracking - Following TypeScript QueryEngine pattern
// TS: permissionDenials: SDKPermissionDenial[]
// ============================================================================

/**
 * @brief Permission denial record
 * Following TypeScript SDKPermissionDenial pattern:
 * - tool_name: Name of the tool that was denied
 * - tool_use_id: ID of the tool use that was denied
 * - tool_input: Input that was denied
 */
struct PermissionDenial {
    std::string tool_name;
    std::string tool_use_id;
    std::string tool_input;  // JSON string of the denied input

    // JSON serialization
    nlohmann::json toJson() const {
        return nlohmann::json{
            {"tool_name", tool_name},
            {"tool_use_id", tool_use_id},
            {"tool_input", tool_input}
        };
    }
};

// ============================================================================
// SDK Message Types - Following TypeScript QueryEngine pattern
// ============================================================================

/**
 * @brief Base message type for all SDK messages
 */
struct SDKMessage {
    virtual ~SDKMessage() = default;  // Make polymorphic for dynamic_cast

    std::string type;  // "result", "user", "assistant", "progress", "system", etc.
    std::string uuid;  // Unique message identifier
    std::optional<std::string> session_id;
    std::optional<std::string> parent_tool_use_id;

    // Additional fields as variant
    std::unordered_map<std::string, std::any> extra;

    template<typename T>
    std::optional<T> get(const std::string& key) const {
        auto it = extra.find(key);
        if (it != extra.end()) {
            try {
                return std::any_cast<T>(it->second);
            } catch (...) {
                return std::nullopt;
            }
        }
        return std::nullopt;
    }

    template<typename T>
    void set(const std::string& key, const T& value) {
        extra[key] = value;
    }

    /**
     * @brief Convert message to JSON (for FFI bridge)
     */
    virtual nlohmann::json toJson() const {
        nlohmann::json j;
        j["type"] = type;
        j["uuid"] = uuid;
        if (session_id) j["session_id"] = *session_id;
        if (parent_tool_use_id) j["parent_tool_use_id"] = *parent_tool_use_id;
        return j;
    }

    /**
     * @brief Set session_id (for compatibility with old code)
     */
    SDKMessage& withSessionId(const std::string& session_id) {
        this->session_id = session_id;
        return *this;
    }

    /**
     * @brief Set parent_tool_use_id (for compatibility with old code)
     */
    SDKMessage& withParentToolUseId(const std::string& parent_tool_use_id) {
        this->parent_tool_use_id = parent_tool_use_id;
        return *this;
    }
};

/**
 * @brief Result message subtype
 */
enum class ResultSubtype {
    SUCCESS,
    ERROR_DURING_EXECUTION,
    ERROR_MAX_TURNS,
    ERROR_MAX_BUDGET_USD,
    ERROR_MAX_STRUCTURED_OUTPUT_RETRIES
};

/**
 * @brief Token usage tracking
 */
struct TokenUsage {
    int prompt_tokens = 0;
    int completion_tokens = 0;
    int total_tokens = 0;
};

/**
 * @brief Result message with query completion info
 */
struct SDKResultMessage : SDKMessage {
    std::string subtype;  // "success", "error_during_execution", etc.
    bool is_error = false;
    int64_t duration_ms = 0;
    int64_t duration_api_ms = 0;
    int num_turns = 0;
    std::string result;  // Final text result
    std::optional<std::string> stop_reason;
    TokenUsage usage;
    std::optional<double> total_cost_usd;
    std::vector<std::string> errors;
    std::vector<PermissionDenial> permission_denials;  // Track permission denials (following TS pattern)

    // Convenience factory
    static SDKResultMessage success(
        const std::string& result,
        int64_t duration_ms,
        const TokenUsage& usage
    ) {
        SDKResultMessage msg;
        msg.type = "result";
        msg.subtype = "success";
        msg.is_error = false;
        msg.result = result;
        msg.duration_ms = duration_ms;
        msg.usage = usage;
        return msg;
    }

    static SDKResultMessage error(
        const std::string& subtype,
        const std::string& error,
        int64_t duration_ms
    ) {
        SDKResultMessage msg;
        msg.type = "result";
        msg.subtype = subtype;
        msg.is_error = true;
        msg.errors = {error};
        msg.duration_ms = duration_ms;
        return msg;
    }

    // Helper to set session_id
    SDKResultMessage& withSessionId(const std::string& session_id) {
        SDKMessage::session_id = session_id;
        return *this;
    }
};

/**
 * @brief Progress/update message during execution
 */
struct SDKProgressMessage : SDKMessage {
    std::string content;
    std::optional<std::string> step_type;  // "thought", "action", "observation"

    static SDKProgressMessage create(const std::string& content, const std::string& step_type = "") {
        SDKProgressMessage msg;
        msg.type = "progress";
        msg.content = content;
        if (!step_type.empty()) {
            msg.step_type = step_type;
        }
        return msg;
    }

    // Helper to set session_id
    SDKProgressMessage& withSessionId(const std::string& session_id) {
        SDKMessage::session_id = session_id;
        return *this;
    }
};

/**
 * @brief System message for internal events
 */
struct SDKSystemMessage : SDKMessage {
    std::optional<std::string> subtype;  // "compact_boundary", "api_error", etc.
    std::optional<std::string> level;    // "info", "warning", "error"

    static SDKSystemMessage create(const std::string& subtype, const std::string& level = "info") {
        SDKSystemMessage msg;
        msg.type = "system";
        msg.subtype = subtype;
        msg.level = level;
        return msg;
    }

    // Helper to set session_id
    SDKSystemMessage& withSessionId(const std::string& session_id) {
        SDKMessage::session_id = session_id;
        return *this;
    }
};

// ============================================================================
// Legacy Types - Keep for compatibility
// ============================================================================

// Message role for chat messages
enum class MessageRole {
    SYSTEM,
    USER,
    ASSISTANT,
    TOOL
};

// JSON serialization for MessageRole
NLOHMANN_JSON_SERIALIZE_ENUM(MessageRole, {
    {MessageRole::SYSTEM, "system"},
    {MessageRole::USER, "user"},
    {MessageRole::ASSISTANT, "assistant"},
    {MessageRole::TOOL, "tool"}
})

// Single message in conversation
struct Message {
    MessageRole role;
    std::string content;
    std::string tool_call_id;  // For tool responses
    std::string tool_name;     // For tool calls
    std::string tool_input;    // JSON string for tool inputs
    std::string stop_reason;   // Stop reason from LLM (following TS pattern)

    Message() = default;
    Message(MessageRole r, const std::string& c)
        : role(r), content(c) {}
};

// JSON serialization for Message
inline void to_json(json& j, const Message& m) {
    j = json{
        {"role", m.role},
        {"content", m.content}
    };
    if (!m.tool_call_id.empty()) {
        j["tool_call_id"] = m.tool_call_id;
    }
    if (!m.tool_name.empty()) {
        j["tool_name"] = m.tool_name;
    }
    if (!m.tool_input.empty()) {
        j["tool_input"] = m.tool_input;
    }
    if (!m.stop_reason.empty()) {
        j["stop_reason"] = m.stop_reason;
    }
}

inline void from_json(const json& j, Message& m) {
    j.at("role").get_to(m.role);
    j.at("content").get_to(m.content);
    if (j.contains("tool_call_id")) {
        j["tool_call_id"].get_to(m.tool_call_id);
    }
    if (j.contains("tool_name")) {
        j["tool_name"].get_to(m.tool_name);
    }
    if (j.contains("tool_input")) {
        j["tool_input"].get_to(m.tool_input);
    }
    if (j.contains("stop_reason")) {
        j["stop_reason"].get_to(m.stop_reason);
    }
}

// Feature flags configuration

// Step type in ReAct loop
enum class StepType {
    THOUGHT,
    ACTION,
    OBSERVATION,
    ERROR
};

/**
 * @brief Tool definition for LLM providers
 * Type-safe structure for passing tool definitions to LLM APIs
 */
struct ToolDefinition {
    std::string name;
    std::string description;
    nlohmann::json input_schema;  // JSON Schema for tool parameters

    // Convenience factory
    static ToolDefinition create(
        const std::string& name,
        const std::string& description,
        const nlohmann::json& input_schema
    ) {
        ToolDefinition def;
        def.name = name;
        def.description = description;
        def.input_schema = input_schema;
        return def;
    }

    // Convert to JSON for API requests
    nlohmann::json toJson() const {
        return nlohmann::json{
            {"name", name},
            {"description", description},
            {"input_schema", input_schema}
        };
    }
};

// Permission levels for tools
enum class PermissionLevel {
    SAFE,         // Safe operations, no confirmation needed
    READ_WRITE,   // Read/write operations, requires confirmation
    EXECUTION,    // Command execution, requires confirmation
    NETWORK,      // Network operations, requires confirmation
    DANGEROUS     // Dangerous operations, requires special confirmation
};

/**
 * @brief Tool use decision result
 * Following TypeScript CanUseToolFn return pattern:
 * - behavior: "allow" | "deny" | "prompt_user"
 * - reason: Optional reason for the decision
 */
struct ToolUseDecision {
    enum class Behavior {
        ALLOW,
        DENY,
        PROMPT_USER
    };

    Behavior behavior;
    std::string reason;  // Optional explanation

    static ToolUseDecision allow(const std::string& reason = "") {
        return ToolUseDecision{Behavior::ALLOW, reason};
    }

    static ToolUseDecision deny(const std::string& reason = "Permission denied") {
        return ToolUseDecision{Behavior::DENY, reason};
    }

    static ToolUseDecision promptUser(const std::string& reason = "User confirmation required") {
        return ToolUseDecision{Behavior::PROMPT_USER, reason};
    }

    bool isAllowed() const { return behavior == Behavior::ALLOW; }
    bool isDenied() const { return behavior == Behavior::DENY; }
    bool requiresPrompt() const { return behavior == Behavior::PROMPT_USER; }
};

// Feature flags configuration
struct FeatureFlags {
    bool enable_streaming = false;
    bool enable_cache = true;
    bool enable_permissions = true;
    bool enable_commands = true;
    bool enable_agents = true;
    int max_history_rounds = 50;
    int max_steps = 100;
    std::chrono::seconds timeout{300};
};

// User state tracking
struct UserState {
    std::string current_user_id;
    std::string working_directory;
    std::vector<std::string> active_queries;
};

// Tool call information
struct ToolCall {
    std::string tool_name;
    std::string tool_input;  // JSON string
    std::string tool_call_id;
};

// Tool result
struct ToolResult {
    std::string tool_name;
    std::string result;
    bool success = true;
    std::string error_message;
};

// Query step information
struct QueryStep {
    StepType type;
    std::string content;
    std::chrono::system_clock::time_point timestamp;
};

// Command arguments
struct CommandArgs {
    std::string command;
    std::vector<std::string> args;
    std::string raw_input;
};

// Command result
struct CommandResult {
    bool success = true;
    std::string output;
    std::string error_message;
};

// Agent information
struct AgentInfo {
    std::string name;
    std::string description;
    std::string system_prompt;
    std::vector<std::string> available_tools;
};

// Agent execution context
struct AgentContext {
    std::string agent_name;
    std::string task;
    std::string user_id;
    std::string query_id;
};

// Agent execution result
struct AgentResult {
    bool success = true;
    std::string result;
    std::string error_message;
};

// ============================================================================
// AskUserQuestion Tool Types - Following TypeScript AskUserQuestionTool pattern
// ============================================================================

/**
 * @brief Option for a question in AskUserQuestionTool
 */
struct QuestionOption {
    std::string label;                          // Display text (1-5 words)
    std::string description;                    // Explanation of the choice
    std::optional<std::string> preview;         // Optional preview content
};

inline void to_json(json& j, const QuestionOption& opt) {
    j = json{{"label", opt.label}, {"description", opt.description}};
    if (opt.preview) j["preview"] = *opt.preview;
}

inline void from_json(const json& j, QuestionOption& opt) {
    j.at("label").get_to(opt.label);
    j.at("description").get_to(opt.description);
    if (j.contains("preview") && !j["preview"].is_null()) {
        opt.preview = j["preview"].get<std::string>();
    }
}

/**
 * @brief A question to ask the user
 */
struct Question {
    std::string question;                       // The question text
    std::string header;                         // Short chip/tag (max 12 chars)
    std::vector<QuestionOption> options;        // 2-4 options
    bool multiSelect = false;                   // Allow multiple selections
};

inline void to_json(json& j, const Question& q) {
    j = json{{"question", q.question}, {"header", q.header},
             {"options", q.options}, {"multiSelect", q.multiSelect}};
}

inline void from_json(const json& j, Question& q) {
    j.at("question").get_to(q.question);
    j.at("header").get_to(q.header);
    j.at("options").get_to(q.options);
    if (j.contains("multiSelect")) {
        j["multiSelect"].get_to(q.multiSelect);
    }
}

/**
 * @brief Annotation for a question answer
 */
struct QuestionAnnotation {
    std::optional<std::string> preview;         // Preview of selected option
    std::optional<std::string> notes;           // User notes on selection
};

inline void to_json(json& j, const QuestionAnnotation& ann) {
    j = json::object();
    if (ann.preview) j["preview"] = *ann.preview;
    if (ann.notes) j["notes"] = *ann.notes;
}

inline void from_json(const json& j, QuestionAnnotation& ann) {
    if (j.contains("preview") && !j["preview"].is_null()) {
        ann.preview = j["preview"].get<std::string>();
    }
    if (j.contains("notes") && !j["notes"].is_null()) {
        ann.notes = j["notes"].get<std::string>();
    }
}

/**
 * @brief Input for AskUserQuestionTool
 */
struct AskUserQuestionInput {
    std::vector<Question> questions;            // 1-4 questions
    std::optional<std::map<std::string, std::string>> answers;        // Pre-filled answers
    std::optional<std::map<std::string, QuestionAnnotation>> annotations;  // Per-question annotations
};

// Custom JSON serialization for AskUserQuestionInput
inline void to_json(json& j, const AskUserQuestionInput& input) {
    j = json{{"questions", input.questions}};
    if (input.answers) j["answers"] = *input.answers;
    if (input.annotations) j["annotations"] = *input.annotations;
}

inline void from_json(const json& j, AskUserQuestionInput& input) {
    j.at("questions").get_to(input.questions);
    if (j.contains("answers")) {
        input.answers = j["answers"].get<std::map<std::string, std::string>>();
    }
    if (j.contains("annotations")) {
        input.annotations = j["annotations"].get<std::map<std::string, QuestionAnnotation>>();
    }
}

/**
 * @brief Answer to a single question
 * Provides structured response instead of raw string
 */
struct QuestionAnswer {
    std::vector<std::string> selections;  // Selected option labels
    std::string custom_text;              // Custom text (when "Other" is selected)
    std::optional<QuestionAnnotation> annotation;  // User annotations (preview, notes)
    bool is_custom = false;               // Whether user entered custom text

    /**
     * @brief Create answer for single selection
     */
    static QuestionAnswer single(const std::string& label) {
        QuestionAnswer ans;
        ans.selections = {label};
        return ans;
    }

    /**
     * @brief Create answer for multiple selections
     */
    static QuestionAnswer multiple(const std::vector<std::string>& labels) {
        QuestionAnswer ans;
        ans.selections = labels;
        return ans;
    }

    /**
     * @brief Create answer with custom text
     */
    static QuestionAnswer custom(const std::string& text) {
        QuestionAnswer ans;
        ans.is_custom = true;
        ans.custom_text = text;
        return ans;
    }

    /**
     * @brief Convert to string (for compatibility)
     */
    std::string toString() const {
        if (is_custom) {
            return custom_text;
        }
        std::string result;
        for (size_t i = 0; i < selections.size(); ++i) {
            if (i > 0) result += ",";
            result += selections[i];
        }
        return result;
    }

    /**
     * @brief Parse from string (legacy compatibility)
     */
    static QuestionAnswer fromString(const std::string& str) {
        // Check if contains commas (multi-select)
        if (str.find(',') != std::string::npos) {
            std::vector<std::string> selections;
            std::istringstream ss(str);
            std::string token;
            while (std::getline(ss, token, ',')) {
                size_t start = token.find_first_not_of(" \t");
                size_t end = token.find_last_not_of(" \t");
                if (start != std::string::npos && end != std::string::npos) {
                    selections.push_back(token.substr(start, end - start + 1));
                }
            }
            return QuestionAnswer::multiple(selections);
        }
        return QuestionAnswer::single(str);
    }
};

/**
 * @brief Output from AskUserQuestionTool
 */
struct AskUserQuestionOutput {
    std::vector<Question> questions;            // Questions that were asked
    std::map<std::string, std::string> answers; // Answers by question text (legacy)
    std::map<std::string, QuestionAnswer> structured_answers;  // Structured answers
    std::optional<std::map<std::string, QuestionAnnotation>> annotations;
};

// Custom JSON serialization for AskUserQuestionOutput
// JSON serialization for QuestionAnswer
inline void to_json(json& j, const QuestionAnswer& ans) {
    j = json{{"selections", ans.selections},
             {"is_custom", ans.is_custom}};
    if (ans.is_custom) j["custom_text"] = ans.custom_text;
    if (ans.annotation) j["annotation"] = *ans.annotation;
}

inline void from_json(const json& j, QuestionAnswer& ans) {
    j.at("selections").get_to(ans.selections);
    j.at("is_custom").get_to(ans.is_custom);
    if (j.contains("custom_text")) {
        ans.custom_text = j["custom_text"].get<std::string>();
    }
    if (j.contains("annotation")) {
        ans.annotation = j["annotation"].get<QuestionAnnotation>();
    }
}

inline void to_json(json& j, const AskUserQuestionOutput& output) {
    j = json{{"questions", output.questions}, {"answers", output.answers}};
    // Include structured answers for new API
    if (!output.structured_answers.empty()) {
        j["structured_answers"] = output.structured_answers;
    }
    if (output.annotations) j["annotations"] = *output.annotations;
}

inline void from_json(const json& j, AskUserQuestionOutput& output) {
    j.at("questions").get_to(output.questions);
    j.at("answers").get_to(output.answers);
    if (j.contains("structured_answers")) {
        output.structured_answers = j["structured_answers"].get<std::map<std::string, QuestionAnswer>>();
    }
    if (j.contains("annotations")) {
        output.annotations = j["annotations"].get<std::map<std::string, QuestionAnnotation>>();
    }
}

// ============================================================================
// Prompt Caching Types - Following Claude Code pattern
// ============================================================================

/**
 * @brief Cache control configuration for prompt blocks
 * Following TypeScript getCacheControl pattern from Claude Code
 */
struct CacheControl {
    std::string type = "ephemeral";       // "ephemeral" is the standard type
    std::optional<std::string> ttl;       // Optional: "5m", "1h"
    std::optional<std::string> scope;     // Optional: "global", "org"

    nlohmann::json toJson() const {
        nlohmann::json j;
        j["type"] = type;
        if (ttl) j["ttl"] = *ttl;
        if (scope) j["scope"] = *scope;
        return j;
    }

    /**
     * @brief Create cache control with global scope
     */
    static CacheControl global(const std::string& ttl = "") {
        CacheControl cc;
        cc.scope = "global";
        if (!ttl.empty()) cc.ttl = ttl;
        return cc;
    }

    /**
     * @brief Create cache control with org scope
     */
    static CacheControl org(const std::string& ttl = "") {
        CacheControl cc;
        cc.scope = "org";
        if (!ttl.empty()) cc.ttl = ttl;
        return cc;
    }

    /**
     * @brief Create ephemeral cache control (default)
     */
    static CacheControl ephemeral() {
        return CacheControl{};
    }
};

/**
 * @brief System prompt block with optional cache control
 * Following TypeScript SystemPromptBlock pattern from Claude Code
 */
struct SystemPromptBlock {
    std::string text;
    std::optional<CacheControl> cache_control;  // If null, no caching

    /**
     * @brief Create block without cache control
     */
    static SystemPromptBlock create(const std::string& text) {
        SystemPromptBlock block;
        block.text = text;
        return block;
    }

    /**
     * @brief Create block with cache control
     */
    static SystemPromptBlock withCache(
        const std::string& text,
        const CacheControl& cache
    ) {
        SystemPromptBlock block;
        block.text = text;
        block.cache_control = cache;
        return block;
    }

    /**
     * @brief Create block with global cache
     */
    static SystemPromptBlock withGlobalCache(
        const std::string& text,
        const std::string& ttl = "1h"
    ) {
        return withCache(text, CacheControl::global(ttl));
    }

    /**
     * @brief Create block with org cache
     */
    static SystemPromptBlock withOrgCache(
        const std::string& text,
        const std::string& ttl = "1h"
    ) {
        return withCache(text, CacheControl::org(ttl));
    }

    /**
     * @brief Convert to JSON for API requests
     */
    nlohmann::json toJson() const {
        nlohmann::json j;
        j["type"] = "text";
        j["text"] = text;
        if (cache_control) {
            j["cache_control"] = cache_control->toJson();
        }
        return j;
    }
};

// ============================================================================
// Bash Tool Types
// ============================================================================

/**
 * @brief Input for BashTool
 */
struct BashInput {
    std::string command;                        // Command to execute
    std::optional<int> timeout_ms;              // Timeout (default 120000ms)
    bool run_in_background = false;             // Run asynchronously
    std::optional<std::string> description;     // What the command does
};

inline void to_json(json& j, const BashInput& input) {
    j = json{{"command", input.command}, {"run_in_background", input.run_in_background}};
    if (input.timeout_ms) j["timeout"] = *input.timeout_ms;
    if (input.description) j["description"] = *input.description;
}

inline void from_json(const json& j, BashInput& input) {
    j.at("command").get_to(input.command);
    if (j.contains("timeout") && !j["timeout"].is_null()) {
        input.timeout_ms = j["timeout"].get<int>();
    }
    if (j.contains("run_in_background")) {
        j["run_in_background"].get_to(input.run_in_background);
    }
    if (j.contains("description") && !j["description"].is_null()) {
        input.description = j["description"].get<std::string>();
    }
}

/**
 * @brief Output from BashTool
 */
struct BashOutput {
    std::string stdout_result;
    std::string stderr_result;
    int exit_code = 0;
    bool timed_out = false;
    bool truncated = false;                     // Output exceeds 30000 chars
};

inline void to_json(json& j, const BashOutput& output) {
    j = json{{"stdout_result", output.stdout_result}, {"stderr_result", output.stderr_result},
             {"exit_code", output.exit_code}, {"timed_out", output.timed_out},
             {"truncated", output.truncated}};
}

inline void from_json(const json& j, BashOutput& output) {
    j.at("stdout_result").get_to(output.stdout_result);
    j.at("stderr_result").get_to(output.stderr_result);
    j.at("exit_code").get_to(output.exit_code);
    j.at("timed_out").get_to(output.timed_out);
    j.at("truncated").get_to(output.truncated);
}

// ============================================================================
// Glob Tool Types
// ============================================================================

/**
 * @brief Input for GlobTool
 */
struct GlobInput {
    std::string pattern;                        // Glob pattern
    std::optional<std::string> path;            // Directory to search (default: cwd)
};

inline void to_json(json& j, const GlobInput& input) {
    j = json{{"pattern", input.pattern}};
    if (input.path) j["path"] = *input.path;
}

inline void from_json(const json& j, GlobInput& input) {
    j.at("pattern").get_to(input.pattern);
    if (j.contains("path") && !j["path"].is_null()) {
        input.path = j["path"].get<std::string>();
    }
}

/**
 * @brief Output from GlobTool
 */
struct GlobOutput {
    std::vector<std::string> filenames;         // Matched file paths
    int num_files = 0;
    int64_t duration_ms = 0;
    bool truncated = false;                     // Limited to 100 files
};

inline void to_json(json& j, const GlobOutput& output) {
    j = json{{"filenames", output.filenames}, {"num_files", output.num_files},
             {"duration_ms", output.duration_ms}, {"truncated", output.truncated}};
}

inline void from_json(const json& j, GlobOutput& output) {
    j.at("filenames").get_to(output.filenames);
    j.at("num_files").get_to(output.num_files);
    j.at("duration_ms").get_to(output.duration_ms);
    j.at("truncated").get_to(output.truncated);
}

// ============================================================================
// Grep Tool Types
// ============================================================================

/**
 * @brief A single match from GrepTool
 */
struct GrepMatch {
    std::string file_path;
    int line_number = 0;
    std::string line_content;
};

inline void to_json(json& j, const GrepMatch& match) {
    j = json{{"file_path", match.file_path}, {"line_number", match.line_number},
             {"line_content", match.line_content}};
}

inline void from_json(const json& j, GrepMatch& match) {
    j.at("file_path").get_to(match.file_path);
    j.at("line_number").get_to(match.line_number);
    j.at("line_content").get_to(match.line_content);
}

/**
 * @brief Input for GrepTool
 */
struct GrepInput {
    std::string pattern;                        // Regex pattern to search
    std::optional<std::string> path;            // Directory/file to search
    std::optional<std::string> glob;            // File pattern filter
    std::optional<std::string> type;            // File type (js, py, rust, etc.)
    std::optional<std::string> output_mode;     // "content", "files_with_matches", "count"
    bool case_insensitive = false;
    bool multiline = false;
    std::optional<int> head_limit;              // Max results
};

inline void to_json(json& j, const GrepInput& input) {
    j = json{{"pattern", input.pattern}, {"case_insensitive", input.case_insensitive},
             {"multiline", input.multiline}};
    if (input.path) j["path"] = *input.path;
    if (input.glob) j["glob"] = *input.glob;
    if (input.type) j["type"] = *input.type;
    if (input.output_mode) j["output_mode"] = *input.output_mode;
    if (input.head_limit) j["head_limit"] = *input.head_limit;
}

inline void from_json(const json& j, GrepInput& input) {
    j.at("pattern").get_to(input.pattern);
    if (j.contains("path") && !j["path"].is_null()) {
        input.path = j["path"].get<std::string>();
    }
    if (j.contains("glob") && !j["glob"].is_null()) {
        input.glob = j["glob"].get<std::string>();
    }
    if (j.contains("type") && !j["type"].is_null()) {
        input.type = j["type"].get<std::string>();
    }
    if (j.contains("output_mode") && !j["output_mode"].is_null()) {
        input.output_mode = j["output_mode"].get<std::string>();
    }
    if (j.contains("case_insensitive")) {
        j["case_insensitive"].get_to(input.case_insensitive);
    }
    if (j.contains("multiline")) {
        j["multiline"].get_to(input.multiline);
    }
    if (j.contains("head_limit") && !j["head_limit"].is_null()) {
        input.head_limit = j["head_limit"].get<int>();
    }
}

/**
 * @brief Output from GrepTool
 */
struct GrepOutput {
    std::vector<GrepMatch> matches;             // For output_mode = "content"
    std::vector<std::string> files;             // For output_mode = "files_with_matches"
    int count = 0;                              // For output_mode = "count"
    std::string output_mode_used;               // Which mode was used
};

inline void to_json(json& j, const GrepOutput& output) {
    j = json{{"matches", output.matches}, {"files", output.files},
             {"count", output.count}, {"output_mode_used", output.output_mode_used}};
}

inline void from_json(const json& j, GrepOutput& output) {
    j.at("matches").get_to(output.matches);
    j.at("files").get_to(output.files);
    j.at("count").get_to(output.count);
    j.at("output_mode_used").get_to(output.output_mode_used);
}

// ============================================================================
// Edit Tool Types
// ============================================================================

/**
 * @brief Input for EditTool
 */
struct EditInput {
    std::string file_path;
    std::string old_string;                     // Must be unique in file
    std::string new_string;                     // Replacement text
    bool replace_all = false;                   // Replace all occurrences
};

inline void to_json(json& j, const EditInput& input) {
    j = json{{"file_path", input.file_path}, {"old_string", input.old_string},
             {"new_string", input.new_string}, {"replace_all", input.replace_all}};
}

inline void from_json(const json& j, EditInput& input) {
    j.at("file_path").get_to(input.file_path);
    j.at("old_string").get_to(input.old_string);
    j.at("new_string").get_to(input.new_string);
    if (j.contains("replace_all")) {
        j["replace_all"].get_to(input.replace_all);
    }
}

// Callback types
using StateChangeCallback = std::function<void()>;
using QueryStepCallback = std::function<void(const QueryStep&)>;
// Template for Future-like result
template<typename T>
class Future {
public:
    Future() = default;

    // Move constructor and assignment
    Future(Future&& other) noexcept {
        std::lock_guard<std::mutex> lock(other.m_mutex);
        m_value = std::move(other.m_value);
        m_ready = other.m_ready;
        other.m_ready = false;
    }

    Future& operator=(Future&& other) noexcept {
        if (this != &other) {
            std::lock(m_mutex, other.m_mutex);
            std::lock_guard<std::mutex> lock1(m_mutex, std::adopt_lock);
            std::lock_guard<std::mutex> lock2(other.m_mutex, std::adopt_lock);
            m_value = std::move(other.m_value);
            m_ready = other.m_ready;
            other.m_ready = false;
        }
        return *this;
    }

    // Delete copy operations
    Future(const Future&) = delete;
    Future& operator=(const Future&) = delete;

    void set(T value) {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_ready) {
            return; // Already set, ignore
        }
        m_value = std::move(value);
        m_ready = true;
        m_cv.notify_one();
    }

    T get(std::chrono::milliseconds timeout = std::chrono::seconds(300)) {
        std::unique_lock<std::mutex> lock(m_mutex);
        if (m_cv.wait_for(lock, timeout, [this] { return m_ready; })) {
            return std::move(m_value);
        }
        throw std::runtime_error("Future timeout");
    }

    bool isReady() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_ready;
    }

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    T m_value;
    bool m_ready = false;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_CORE_TYPES_H
