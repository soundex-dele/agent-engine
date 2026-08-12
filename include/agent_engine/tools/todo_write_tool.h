#ifndef AGENT_ENGINE_TOOLS_TODO_WRITE_TOOL_H
#define AGENT_ENGINE_TOOLS_TODO_WRITE_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include <string>
#include <vector>
#include <memory>

namespace agent_engine {

/**
 * @brief Single todo item
 */
struct TodoItem {
    std::string content;
    std::string status;  // "pending", "in_progress", "completed"
    std::string active_form;

    nlohmann::json toJson() const {
        nlohmann::json j;
        j["content"] = content;
        j["status"] = status;
        j["activeForm"] = active_form;
        return j;
    }

    static TodoItem fromJson(const nlohmann::json& j) {
        TodoItem item;
        item.content = j.value("content", "");
        item.status = j.value("status", "pending");
        item.active_form = j.value("activeForm", "");
        return item;
    }
};

/**
 * @brief Tool for managing the session task checklist
 *
 * Following TypeScript TodoWriteTool pattern from Claude Code.
 * Used to track progress during multi-step tasks.
 *
 * Features:
 * - Create and update todo lists
 * - Track task status (pending, in_progress, completed)
 * - Auto-clear when all tasks are completed
 * - Persistent storage during session
 */
class TodoWriteTool : public Tool {
public:
    static constexpr const char* TOOL_NAME = "TodoWrite";
    static constexpr const char* TOOL_DESCRIPTION = "Manage the session task checklist. Use this tool to track progress during multi-step tasks.";

    TodoWriteTool();
    ~TodoWriteTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing todo list
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

    /**
     * @brief Get current todo list
     * @return Current todo items
     */
    std::vector<TodoItem> getCurrentTodos() const;

    /**
     * @brief Set todo list from external source
     * @param todos Todo items to set
     */
    void setCurrentTodos(const std::vector<TodoItem>& todos);

private:
    /**
     * @brief Validate todo list structure
     * @param todos Todo items to validate
     * @return true if valid
     */
    bool validateTodos(const std::vector<TodoItem>& todos) const;

    /**
     * @brief Check if all todos are completed
     * @param todos Todo items to check
     * @return true if all completed
     */
    bool areAllCompleted(const std::vector<TodoItem>& todos) const;

    /**
     * @brief Check if exactly one todo is in_progress
     * @param todos Todo items to check
     * @return true if exactly one is in_progress
     */
    bool hasOneInProgress(const std::vector<TodoItem>& todos) const;

    mutable std::mutex m_mutex;
    std::vector<TodoItem> m_currentTodos;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_TODO_WRITE_TOOL_H
