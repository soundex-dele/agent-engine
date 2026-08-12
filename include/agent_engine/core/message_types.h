#ifndef AGENT_ENGINE_CORE_MESSAGE_TYPES_H
#define AGENT_ENGINE_CORE_MESSAGE_TYPES_H

#include "types.h"
#include <string>
#include <vector>
#include <optional>
#include <chrono>
#include <atomic>
#include <sstream>
#include <iomanip>
#include <nlohmann/json.hpp>

namespace agent_engine {

// ============================================================================
// 消息类型定义 (兼容 Claude Code 消息格式)
// ============================================================================

// Add timestamp_ms field and toJson() to SDKMessage from types.h
// We use the extra map to store timestamp_ms

/**
 * @brief 工具使用消息 (AssistantToolUseMessage)
 *
 * 用于通知助手正在使用工具。
 */
struct SDKToolUseMessage : SDKMessage {
    std::string tool_use_id;
    std::string tool_name;
    std::string tool_input;  // JSON string
    std::string status;       // "executing", "completed", "error"

    SDKToolUseMessage() {
        type = "tool_use";
    }

    static SDKToolUseMessage create(
        const std::string& tool_use_id,
        const std::string& tool_name,
        const std::string& tool_input,
        const std::string& status = "executing"
    ) {
        SDKToolUseMessage msg;
        msg.type = "tool_use";  // Explicitly set type to ensure it's correct
        msg.tool_use_id = tool_use_id;
        msg.tool_name = tool_name;
        msg.tool_input = tool_input;
        msg.status = status;
        return msg;
    }

    nlohmann::json toJson() const {
        nlohmann::json j;
        j["type"] = type;
        j["uuid"] = uuid;
        if (session_id) j["session_id"] = *session_id;
        if (parent_tool_use_id) j["parent_tool_use_id"] = *parent_tool_use_id;
        j["tool_use_id"] = tool_use_id;
        j["tool_name"] = tool_name;
        j["tool_input"] = nlohmann::json::parse(tool_input);
        j["status"] = status;
        return j;
    }
};

/**
 * @brief 工具结果消息 (UserToolResultMessage)
 *
 * 用于返回工具执行结果。
 */
struct SDKToolResultMessage : SDKMessage {
    std::string tool_use_id;
    std::string tool_name;
    std::string content;
    bool is_error;
    std::string error_message;

    SDKToolResultMessage() : is_error(false) {
        type = "tool_result";
    }

    static SDKToolResultMessage create(
        const std::string& tool_use_id,
        const std::string& tool_name,
        const std::string& content,
        bool is_error = false,
        const std::string& error_message = ""
    ) {
        SDKToolResultMessage msg;
        msg.type = "tool_result";  // Explicitly set type to ensure it's correct
        msg.tool_use_id = tool_use_id;
        msg.tool_name = tool_name;
        msg.content = content;
        msg.is_error = is_error;
        msg.error_message = error_message;
        return msg;
    }

    nlohmann::json toJson() const {
        nlohmann::json j;
        j["type"] = type;
        j["uuid"] = uuid;
        if (session_id) j["session_id"] = *session_id;
        if (parent_tool_use_id) j["parent_tool_use_id"] = *parent_tool_use_id;
        j["tool_use_id"] = tool_use_id;
        j["tool_name"] = tool_name;
        j["content"] = content;
        j["is_error"] = is_error;
        if (is_error && !error_message.empty()) {
            j["error_message"] = error_message;
        }
        return j;
    }
};

// ============================================================================
// 工厂函数
// ============================================================================

/**
 * @brief 生成唯一 UUID
 */
inline std::string generateUUID() {
    static std::atomic<uint64_t> counter{0};
    uint64_t id = ++counter;

    // 简单的 UUID 生成 (生产环境应使用 proper UUID 库)
    std::stringstream ss;
    ss << "msg_" << std::hex << std::setw(16) << std::setfill('0') << id;
    return ss.str();
}

/**
 * @brief 生成唯一查询 ID
 */
inline std::string generateQueryId() {
    static std::atomic<uint64_t> counter{0};
    uint64_t id = ++counter;

    std::stringstream ss;
    ss << "query_" << std::hex << std::setw(16) << std::setfill('0') << id;
    return ss.str();
}

} // namespace agent_engine

#endif // AGENT_ENGINE_CORE_MESSAGE_TYPES_H
