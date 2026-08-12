#ifndef AGENT_ENGINE_LLM_SSE_PARSER_H
#define AGENT_ENGINE_LLM_SSE_PARSER_H

#include <string>
#include <functional>
#include <vector>
#include <nlohmann/json.hpp>

namespace agent_engine {

/**
 * @brief SSE 事件类型
 */
struct SSEEvent {
    std::string event_type;  // "message_start", "content_block_start", "content_block_delta", "message_delta", etc.
    std::string data;        // JSON 数据
    size_t index;            // 事件索引

    SSEEvent() : index(0) {}
};

/**
 * @brief 流式内容块
 */
struct StreamContentBlock {
    std::string type;        // "text", "tool_use"
    std::string text;        // 文本内容（仅 type="text"）
    std::string tool_use_id; // 工具调用 ID（仅 type="tool_use"）
    std::string tool_name;   // 工具名称（仅 type="tool_use"）
    nlohmann::json tool_input;   // 工具输入（仅 type="tool_use"）
    std::string tool_input_raw;  // 累积的 partial_json 片段（在 content_block_stop 解析）

    StreamContentBlock() = default;
};

/**
 * @brief 流式解析状态
 */
struct StreamState {
    // 消息级别状态
    std::string message_id;
    std::string model;
    bool message_started = false;
    bool message_done = false;

    // 内容块状态
    std::vector<StreamContentBlock> content_blocks;
    size_t current_block_index = 0;

    // 累积的文本内容
    std::string accumulated_text;

    // 累积的工具调用
    std::vector<nlohmann::json> tool_calls;

    // Token 使用
    int prompt_tokens = 0;
    int completion_tokens = 0;

    // 停止原因
    std::string stop_reason;
};

/**
 * @brief SSE 事件回调
 */
using SSEEventCallback = std::function<void(const SSEEvent&, StreamState&)>;

/**
 * @brief SSE 解析器
 *
 * 解析 Anthropic API 的 Server-Sent Events 流。
 * 支持的事件类型：
 * - message_start: 消息开始
 * - content_block_start: 内容块开始
 * - content_block_delta: 内容块增量
 * - content_block_stop: 内容块结束
 * - message_delta: 消息增量（token 使用等）
 * - message_stop: 消息结束
 */
class SSEParser {
public:
    SSEParser();
    ~SSEParser() = default;

    /**
     * @brief 解析 SSE 数据块
     *
     * @param chunk 来自服务器的原始数据块
     * @param callback 事件回调函数
     */
    void parse(const std::string& chunk, SSEEventCallback callback);

    /**
     * @brief 重置解析器状态
     */
    void reset();

    /**
     * @brief 获取当前解析状态
     */
    const StreamState& getState() const { return m_state; }

private:
    StreamState m_state;
    std::string m_buffer;   // 未完成的数据缓冲区
    SSEEvent m_pending;     // 跨行累积中的当前事件（event:/data: 直到空行边界）
    size_t m_eventIndex{0}; // 已分派事件的单调计数（写入 SSEEvent::index）

    /**
     * @brief 分派一个完整累积的 SSE 事件（在空行边界调用）。按 event_type 路由到
     *        handle* 状态更新器，并触发回调。
     */
    void dispatchEvent(const SSEEvent& event, SSEEventCallback callback);

    /**
     * @brief 处理消息开始事件
     */
    void handleMessageStart(const nlohmann::json& data);

    /**
     * @brief 处理内容块开始事件
     */
    void handleContentBlockStart(const nlohmann::json& data);

    /**
     * @brief 处理内容块增量事件
     */
    void handleContentBlockDelta(const nlohmann::json& data);

    /**
     * @brief 处理内容块结束事件
     */
    void handleContentBlockStop();

    /**
     * @brief 处理消息增量事件
     */
    void handleMessageDelta(const nlohmann::json& data);

    /**
     * @brief 处理消息结束事件
     */
    void handleMessageStop(const nlohmann::json& data);

    /**
     * @brief 处理错误事件
     */
    void handleError(const nlohmann::json& data);

    /**
     * @brief 处理 ping 事件
     */
    void handlePing();
};

} // namespace agent_engine

#endif // AGENT_ENGINE_LLM_SSE_PARSER_H
