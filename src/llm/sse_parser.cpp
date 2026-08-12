#include "agent_engine/llm/sse_parser.h"
#include <sstream>
#include <algorithm>

namespace agent_engine {

// ============================================================================
// SSEParser Implementation
// ============================================================================

SSEParser::SSEParser() {
    reset();
}

void SSEParser::reset() {
    m_state = StreamState();
    m_buffer.clear();
    m_pending = SSEEvent{};
    m_eventIndex = 0;
}

void SSEParser::parse(const std::string& chunk, SSEEventCallback callback) {
    if (!callback) {
        return;
    }

    // Accumulate new bytes, then process complete (\n-terminated) lines. Per the
    // SSE spec an event is the set of field lines up to a blank line: "event:"
    // sets the type, one or more "data:" lines carry the payload (joined by
    // '\n'), and the blank line dispatches the accumulated event. The previous
    // implementation built a fresh SSEEvent per line and dispatched on the
    // "data:" line, so the "event:" type set on the preceding line was lost and
    // no event_type branch ever matched — leaving Anthropic streaming empty.
    m_buffer += chunk;

    size_t pos = 0;
    while ((pos = m_buffer.find('\n')) != std::string::npos) {
        std::string line = m_buffer.substr(0, pos);
        m_buffer.erase(0, pos + 1);

        // Strip a trailing carriage return (CRLF endings).
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        // A blank line is the SSE event dispatch boundary.
        if (line.empty()) {
            if (!m_pending.data.empty()) {
                m_pending.index = m_eventIndex++;
                dispatchEvent(m_pending, callback);
            }
            m_pending = SSEEvent{};
            continue;
        }

        // Comment lines start with ':'.
        if (line[0] == ':') {
            continue;
        }

        // Field line: "<field>:<value>" with an optional single leading space
        // after the colon. Only "event" and "data" are consumed; "id"/"retry"
        // and unknown fields are ignored.
        const size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        std::string field = line.substr(0, colon);
        std::string value = line.substr(colon + 1);
        if (!value.empty() && value[0] == ' ') {
            value.erase(0, 1);
        }

        if (field == "event") {
            m_pending.event_type = value;
        } else if (field == "data") {
            if (!m_pending.data.empty()) {
                m_pending.data += '\n';
            }
            m_pending.data += value;
        }
    }
}

void SSEParser::dispatchEvent(const SSEEvent& event, SSEEventCallback callback) {
    // Route by event type to the state updaters, then invoke the callback so
    // callers (e.g. AnthropicProvider) can react per event.
    try {
        if (event.event_type == "message_start") {
            nlohmann::json data = nlohmann::json::parse(event.data);
            handleMessageStart(data);
            callback(event, m_state);
        }
        else if (event.event_type == "content_block_start") {
            nlohmann::json data = nlohmann::json::parse(event.data);
            handleContentBlockStart(data);
            callback(event, m_state);
        }
        else if (event.event_type == "content_block_delta") {
            nlohmann::json data = nlohmann::json::parse(event.data);
            handleContentBlockDelta(data);
            callback(event, m_state);
        }
        else if (event.event_type == "content_block_stop") {
            handleContentBlockStop();
            callback(event, m_state);
        }
        else if (event.event_type == "message_delta") {
            nlohmann::json data = nlohmann::json::parse(event.data);
            handleMessageDelta(data);
            callback(event, m_state);
        }
        else if (event.event_type == "message_stop") {
            handleMessageStop(nlohmann::json::parse(event.data));
            callback(event, m_state);
        }
        else if (event.event_type == "error") {
            nlohmann::json data = nlohmann::json::parse(event.data);
            handleError(data);
            callback(event, m_state);
        }
        else if (event.event_type == "ping") {
            handlePing();
            // Ping 事件不需要回调
        }

    } catch (const nlohmann::json::exception& e) {
        // JSON 解析错误，创建错误事件
        SSEEvent errorEvent;
        errorEvent.event_type = "parse_error";
        errorEvent.data = e.what();
        callback(errorEvent, m_state);
    }
}

void SSEParser::handleMessageStart(const nlohmann::json& data) {
    m_state.message_started = true;

    if (data.contains("message")) {
        auto& message = data["message"];
        m_state.message_id = message.value("id", "");
        m_state.model = message.value("model", "");

        if (message.contains("usage")) {
            m_state.prompt_tokens = message["usage"].value("input_tokens", 0);
        }
    }
}

void SSEParser::handleContentBlockStart(const nlohmann::json& data) {
    if (data.contains("content_block")) {
        auto& contentBlock = data["content_block"];
        StreamContentBlock block;

        block.type = contentBlock.value("type", "");

        if (block.type == "text") {
            // 文本块
            block.text = contentBlock.value("text", "");
        } else if (block.type == "tool_use") {
            // 工具使用块
            block.tool_use_id = contentBlock.value("id", "");
            block.tool_name = contentBlock.value("name", "");
            if (contentBlock.contains("input")) {
                block.tool_input = contentBlock["input"];
            }
        }

        m_state.content_blocks.push_back(block);
        m_state.current_block_index = m_state.content_blocks.size() - 1;
    }
}

void SSEParser::handleContentBlockDelta(const nlohmann::json& data) {
    if (data.contains("index")) {
        m_state.current_block_index = data["index"].get<size_t>();
    }

    if (!data.contains("delta")) {
        return;
    }
    auto& delta = data["delta"];

    // 确保有当前内容块
    while (m_state.content_blocks.size() <= m_state.current_block_index) {
        m_state.content_blocks.push_back(StreamContentBlock());
    }

    auto& block = m_state.content_blocks[m_state.current_block_index];

    // NOTE: the delta's "type" (e.g. "text_delta"/"input_json_delta") is
    // distinct from the content block's "type" ("text"/"tool_use"). Dispatch on
    // the delta type WITHOUT clobbering block.type — the previous code overwrote
    // block.type with the delta type, so the text/tool accumulation checks never
    // matched and nothing was accumulated.
    const std::string deltaType = delta.value("type", "");
    if (deltaType == "text_delta") {
        if (delta.contains("text")) {
            const std::string textDelta = delta["text"].get<std::string>();
            block.text += textDelta;
            m_state.accumulated_text += textDelta;
        }
    } else if (deltaType == "input_json_delta") {
        // Tool arguments stream as partial-JSON fragments that are only valid
        // once concatenated. Accumulate the raw fragments and parse the whole
        // at content_block_stop; parsing each fragment mid-stream fails.
        if (delta.contains("partial_json")) {
            block.tool_input_raw += delta["partial_json"].get<std::string>();
        }
    }
}

void SSEParser::handleContentBlockStop() {
    // Finalize the current content block. For a tool_use block, parse the
    // accumulated partial-JSON fragments into the argument object now that the
    // complete text is available. The block index is driven explicitly by the
    // "index" field on subsequent start/delta frames, so it is not advanced
    // here.
    if (m_state.current_block_index >= m_state.content_blocks.size()) {
        return;
    }
    auto& block = m_state.content_blocks[m_state.current_block_index];
    if (block.type == "tool_use" && !block.tool_input_raw.empty()) {
        try {
            block.tool_input = nlohmann::json::parse(block.tool_input_raw);
        } catch (...) {
            // Malformed argument JSON — leave any previously set tool_input.
        }
    }
}

void SSEParser::handleMessageDelta(const nlohmann::json& data) {
    if (data.contains("delta")) {
        auto& delta = data["delta"];
        if (delta.contains("stop_reason")) {
            m_state.stop_reason = delta["stop_reason"].get<std::string>();
        }
    }

    if (data.contains("usage")) {
        auto& usage = data["usage"];
        m_state.completion_tokens = usage.value("output_tokens", 0);
    }
}

void SSEParser::handleMessageStop(const nlohmann::json& data) {
    m_state.message_done = true;

    // 构建工具调用列表
    for (const auto& block : m_state.content_blocks) {
        if (block.type == "tool_use") {
            nlohmann::json tool_call;
            tool_call["tool_name"] = block.tool_name;
            tool_call["tool_use_id"] = block.tool_use_id;
            tool_call["tool_input"] = block.tool_input;
            m_state.tool_calls.push_back(tool_call);
        }
    }
}

void SSEParser::handleError(const nlohmann::json& data) {
    // 错误处理
    m_state.message_done = true;
    m_state.stop_reason = "error";
}

void SSEParser::handlePing() {
    // Ping 事件，无需处理
}

} // namespace agent_engine
