#include "agent_engine/protocol/chat_completion_codec.h"

#include <string>
#include <utility>

namespace agent_engine {

namespace {

// Build a protocol failure result with the given message.
Result<ChatCompletionResponse> protocolFailure(const std::string& message) {
    return Result<ChatCompletionResponse>::failure(
        AgentError(ErrorCode::Protocol, message));
}

// Map an OpenAI role string to a claw MessageRole (default ASSISTANT, which
// is what the chat completions API returns for the choice message).
agent_engine::MessageRole roleFromString(const std::string& s) {
    if (s == "system") return agent_engine::MessageRole::SYSTEM;
    if (s == "user") return agent_engine::MessageRole::USER;
    if (s == "tool") return agent_engine::MessageRole::TOOL;
    return agent_engine::MessageRole::ASSISTANT;
}

}  // namespace

// ----------------------------------------------------------------------------
// encodeRequest
// ----------------------------------------------------------------------------
//
// Encodes a ChatCompletionRequest to the OpenAI chat completions JSON body.
// claw Messages map one-for-one to OpenAI message objects:
//   - system/user: {role, content}
//   - assistant (no tool call): {role, content}
//   - assistant tool-call Message: coalesced — consecutive assistant
//     tool-call Messages are merged into one assistant message object with a
//     multi-entry `tool_calls` array (text content from the first, empty on
//     the rest), matching the OpenAI wire shape.
//   - tool: {role:"tool", tool_call_id, content}
nlohmann::json ChatCompletionCodec::encodeRequest(const ChatCompletionRequest& r) {
    nlohmann::json body{{"model", r.model},
                        {"messages", nlohmann::json::array()},
                        {"parallel_tool_calls", false},
                        {"max_completion_tokens", r.maxCompletionTokens}};

    nlohmann::json messages = nlohmann::json::array();
    for (const auto& message : r.messages) {
        using MR = agent_engine::MessageRole;
        if (message.role == MR::SYSTEM || message.role == MR::USER) {
            messages.push_back({{"role", message.role},
                                {"content", message.content}});
            continue;
        }
        if (message.role == MR::TOOL) {
            nlohmann::json m{{"role", message.role},
                             {"content", message.content}};
            if (!message.tool_call_id.empty()) {
                m["tool_call_id"] = message.tool_call_id;
            }
            if (!message.tool_name.empty()) {
                m["name"] = message.tool_name;
            }
            messages.push_back(std::move(m));
            continue;
        }
        // ASSISTANT with a tool call: coalesce consecutive tool-call Messages
        // into the previous assistant object's tool_calls array (same shape as
        // the original multi-call ChatMessage).
        if (!message.tool_name.empty()) {
            nlohmann::json call = {
                {"id", message.tool_call_id},
                {"type", "function"},
                {"function", {{"name", message.tool_name},
                              {"arguments", message.tool_input}}}
            };
            if (!messages.empty() && messages.back().contains("tool_calls")) {
                messages.back()["tool_calls"].push_back(std::move(call));
            } else {
                nlohmann::json m{{"role", message.role},
                                 {"content", message.content.empty()
                                                  ? nlohmann::json(nullptr)
                                                  : nlohmann::json(message.content)},
                                 {"tool_calls", nlohmann::json::array({std::move(call)})}};
                messages.push_back(std::move(m));
            }
            continue;
        }
        // ASSISTANT plain text (no tool call).
        messages.push_back({{"role", message.role},
                            {"content", message.content.empty()
                                            ? nlohmann::json(nullptr)
                                            : nlohmann::json(message.content)}});
    }
    body["messages"] = std::move(messages);

    if (!r.tools.empty()) {
        nlohmann::json tools = nlohmann::json::array();
        for (const auto& tool : r.tools) {
            tools.push_back({
                {"type", "function"},
                {"function", {{"name", tool.name},
                              {"description", tool.description},
                              {"parameters", tool.input_schema}}}
            });
        }
        body["tools"] = std::move(tools);
    }

    return body;
}

// ----------------------------------------------------------------------------
// decodeResponse
// ----------------------------------------------------------------------------
Result<ChatCompletionResponse> ChatCompletionCodec::decodeResponse(const nlohmann::json& body) {
    // choices must exist and be a non-empty array.
    if (!body.contains("choices") || !body["choices"].is_array() ||
        body["choices"].empty()) {
        return protocolFailure("Chat completion response missing or empty 'choices'");
    }

    const auto& choice = body["choices"][0];
    if (!choice.is_object()) {
        return protocolFailure("Chat completion choice is not an object");
    }

    ChatCompletionResponse response;

    // finish_reason (optional but always present in real responses).
    if (choice.contains("finish_reason") && !choice["finish_reason"].is_null()) {
        response.finishReason = choice["finish_reason"].get<std::string>();
    }

    // message object must be present.
    if (!choice.contains("message") || !choice["message"].is_object()) {
        return protocolFailure("Chat completion choice missing 'message' object");
    }
    const auto& msg = choice["message"];

    // role -> claw MessageRole (default ASSISTANT).
    agent_engine::MessageRole role = agent_engine::MessageRole::ASSISTANT;
    if (msg.contains("role") && msg["role"].is_string()) {
        role = roleFromString(msg["role"].get<std::string>());
    }

    // content: may be a string, null, or absent. Accept null when tool calls
    // are present.
    std::string content;
    if (msg.contains("content")) {
        if (msg["content"].is_string()) {
            content = msg["content"].get<std::string>();
        } else if (!msg["content"].is_null()) {
            return protocolFailure(
                "Chat completion 'content' is neither string nor null");
        }
    }

    // tool_calls: optional array of tool invocations. Each tool call becomes
    // its own claw assistant Message (text content on the first entry, empty
    // on the rest), preserving order and tool_call_ids. This mirrors the claw
    // one-tool-call-per-Message model.
    bool hasToolCalls = msg.contains("tool_calls") && msg["tool_calls"].is_array() &&
                        !msg["tool_calls"].empty();
    if (msg.contains("tool_calls") && !msg["tool_calls"].is_array()) {
        return protocolFailure("Chat completion 'tool_calls' is not an array");
    }

    if (hasToolCalls) {
        bool first = true;
        for (const auto& tcJson : msg["tool_calls"]) {
            if (!tcJson.is_object()) {
                return protocolFailure("Tool call entry is not an object");
            }
            if (!tcJson.contains("id") || !tcJson["id"].is_string()) {
                return protocolFailure("Tool call missing string 'id'");
            }
            if (!tcJson.contains("type") || !tcJson["type"].is_string()) {
                return protocolFailure("Tool call missing string 'type'");
            }
            if (!tcJson.contains("function") || !tcJson["function"].is_object()) {
                return protocolFailure("Tool call missing 'function' object");
            }
            const auto& fn = tcJson["function"];
            if (!fn.contains("name") || !fn["name"].is_string()) {
                return protocolFailure("Tool call function missing string 'name'");
            }
            if (!fn.contains("arguments") || !fn["arguments"].is_string()) {
                return protocolFailure("Tool call function missing string 'arguments'");
            }

            agent_engine::Message m;
            m.role = role;
            m.content = first ? content : std::string{};
            m.tool_call_id = tcJson["id"].get<std::string>();
            m.tool_name = fn["name"].get<std::string>();
            m.tool_input = fn["arguments"].get<std::string>();
            response.messages.push_back(std::move(m));
            first = false;
        }
    } else {
        // No tool calls: a single Message carrying the assistant text content.
        agent_engine::Message m;
        m.role = role;
        m.content = content;
        response.messages.push_back(std::move(m));
    }

    // usage: optional, but when present must be an object.
    if (body.contains("usage")) {
        if (!body["usage"].is_object()) {
            return protocolFailure("Chat completion 'usage' is not an object");
        }
        const auto& usage = body["usage"];
        if (usage.contains("prompt_tokens") && usage["prompt_tokens"].is_number_integer()) {
            response.usage.prompt_tokens = usage["prompt_tokens"].get<int>();
        }
        if (usage.contains("completion_tokens") && usage["completion_tokens"].is_number_integer()) {
            response.usage.completion_tokens = usage["completion_tokens"].get<int>();
        }
        if (usage.contains("total_tokens") && usage["total_tokens"].is_number_integer()) {
            response.usage.total_tokens = usage["total_tokens"].get<int>();
        }
    }

    return Result<ChatCompletionResponse>::success(std::move(response));
}

}  // namespace agent_engine
