#ifndef AGENT_WORKFLOW_PROTOCOL_CHAT_COMPLETION_CODEC_H
#define AGENT_WORKFLOW_PROTOCOL_CHAT_COMPLETION_CODEC_H

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "agent_engine/core/types.h"  // agent_engine::Message, ToolDefinition, TokenUsage, MessageRole
#include "agent_engine/protocol/result.h"

namespace agent_engine {

// ============================================================================
// ChatCompletionRequest
// ============================================================================
//
// The request body sent to POST /v1/chat/completions. Only the fields the
// agent workflow runtime uses are modeled here. Messages and tools use the
// claw types directly (no adapter): each claw Message serializes to one
// OpenAI message object; a claw assistant tool-call Message serializes as a
// single-entry `tool_calls` array entry on the assistant message.
//
// NOTE on multi-tool assistant turns: claw holds one tool call per Message,
// so an OpenAI assistant message that requests N tool calls is represented
// here as N claw Messages (the first carrying the assistant text content,
// the rest with empty content). encodeRequest() coalesces consecutive
// assistant tool-call Messages into a single OpenAI assistant message object
// with a multi-entry `tool_calls` array, matching the OpenAI wire shape.
struct ChatCompletionRequest {
    std::string model;                          // Model id, e.g. "gpt-4.1".
    std::vector<agent_engine::Message> messages;  // Conversation messages (claw shape).
    std::vector<agent_engine::ToolDefinition> tools;  // Optional function tools.
    bool parallelToolCalls = false;             // Codec always emits false.
    int maxCompletionTokens = 4096;              // Cap on generated tokens.
};

// ============================================================================
// ChatCompletionResponse
// ============================================================================
//
// The decoded result of a chat completion. Only `choices[0]` is consumed;
// later choices (n>1) are ignored. The decoded assistant message is returned
// as a vector of claw Messages: one carrying the assistant text content (if
// any), plus one per tool call (text content empty on the tool-call entries).
// This mirrors the claw one-tool-call-per-Message model and lets
// AssistantDispatchNode push them straight into session().messages.
struct ChatCompletionResponse {
    std::string finishReason;  // "stop", "tool_calls", "length", ...
    std::vector<agent_engine::Message> messages;  // Decoded assistant message(s).
    agent_engine::TokenUsage usage;  // Token accounting.

    // True when the assistant message carried at least one tool call.
    bool hasToolCalls() const noexcept {
        for (const auto& m : messages) {
            if (m.role == agent_engine::MessageRole::ASSISTANT &&
                !m.tool_name.empty()) {
                return true;
            }
        }
        return false;
    }

    // The assistant text content (the content of the first assistant Message,
    // empty when absent). Used by AssistantDispatchNode for the final-response
    // branch.
    std::string assistantContent() const {
        for (const auto& m : messages) {
            if (m.role == agent_engine::MessageRole::ASSISTANT) {
                return m.content;
            }
        }
        return {};
    }
};

// ============================================================================
// ChatCompletionCodec
// ============================================================================
//
// Pure JSON (de)serialization for the chat completions protocol. Stateless
// static methods so no instance is required.
class ChatCompletionCodec {
public:
    // Encode a request into the OpenAI chat completions JSON body.
    // `parallel_tool_calls` is always serialized as false (per the
    // non-streaming native tool-calling contract). Consecutive assistant
    // tool-call Messages are coalesced into one assistant message object.
    static nlohmann::json encodeRequest(const ChatCompletionRequest& r);

    // Decode a chat completion response body. Only `choices[0]` is read.
    // Accepts `content: null` when tool calls are present. Returns the
    // assistant message as a vector of claw Messages (one text Message + one
    // per tool call, content empty on the tool-call entries). Returns failure
    // with ErrorCode::Protocol on malformed structure (missing/empty choices,
    // malformed tool call shape, or a non-object `usage`).
    static Result<ChatCompletionResponse> decodeResponse(const nlohmann::json& body);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_PROTOCOL_CHAT_COMPLETION_CODEC_H
