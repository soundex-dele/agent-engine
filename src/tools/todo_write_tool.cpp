#include "agent_engine/tools/todo_write_tool.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>

namespace agent_engine {

// ============================================================================
// Constructor/Destructor
// ============================================================================

TodoWriteTool::TodoWriteTool() {
    LOG_INFO("AgentEngine", "TodoWriteTool: Initialized");
}

// ============================================================================
// Tool Interface
// ============================================================================

Tool::Info TodoWriteTool::getInfo() const {
    Info info;
    info.name = TOOL_NAME;
    info.description = TOOL_DESCRIPTION;
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "todos": {
                "type": "array",
                "description": "The updated todo list",
                "items": {
                    "type": "object",
                    "properties": {
                        "content": {
                            "type": "string",
                            "description": "The imperative form describing what needs to be done"
                        },
                        "status": {
                            "type": "string",
                            "enum": ["pending", "in_progress", "completed"],
                            "description": "Current status of the task"
                        },
                        "activeForm": {
                            "type": "string",
                            "description": "Present continuous form shown during execution"
                        }
                    },
                    "required": ["content", "status", "activeForm"]
                }
            }
        },
        "required": ["todos"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

Future<ToolResult> TodoWriteTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    ToolResult result;
    result.success = false;
    result.tool_name = "TodoWrite";

    try {
        // Parse input JSON
        nlohmann::json input = nlohmann::json::parse(input_json);

        if (!input.contains("todos") || !input["todos"].is_array()) {
            result.success = false;
            result.error_message = "Missing or invalid 'todos' parameter";
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        // Parse todo items
        std::vector<TodoItem> newTodos;
        for (const auto& itemJson : input["todos"]) {
            TodoItem item = TodoItem::fromJson(itemJson);
            newTodos.push_back(item);
        }

        // Validate todos
        if (!validateTodos(newTodos)) {
            result.success = false;
            result.error_message = "Invalid todo list: Must have at least one item, and exactly one item must be 'in_progress'";
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        // Get old todos for response
        std::vector<TodoItem> oldTodos = getCurrentTodos();

        // Update todos (clear if all completed)
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (areAllCompleted(newTodos)) {
                m_currentTodos.clear();
                LOG_INFO("AgentEngine", "TodoWriteTool: All tasks completed, clearing todo list");
            } else {
                m_currentTodos = newTodos;
            }
        }

        // Build response
        std::ostringstream message;
        message << "Todo list updated successfully.\n";

        // Show current status
        int pending = 0, inProgress = 0, completed = 0;
        for (const auto& todo : newTodos) {
            if (todo.status == "pending") pending++;
            else if (todo.status == "in_progress") inProgress++;
            else if (todo.status == "completed") completed++;
        }

        message << "\nCurrent status: " << completed << " completed, "
                << inProgress << " in progress, " << pending << " pending.";

        result.success = true;
        result.result = message.str();

        LOG_INFO("AgentEngine", "TodoWriteTool: Updated todo list with " << newTodos.size() << " items");

    } catch (const nlohmann::json::parse_error& e) {
        result.success = false;
        result.error_message = "JSON parse error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "TodoWriteTool: " << result.error_message);
    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = "Error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "TodoWriteTool: " << result.error_message);
    }

    future.set(result);
    return future;
}

// ============================================================================
// Public Methods
// ============================================================================

std::vector<TodoItem> TodoWriteTool::getCurrentTodos() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_currentTodos;
}

void TodoWriteTool::setCurrentTodos(const std::vector<TodoItem>& todos) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_currentTodos = todos;
}

// ============================================================================
// Private Methods
// ============================================================================

bool TodoWriteTool::validateTodos(const std::vector<TodoItem>& todos) const {
    if (todos.empty()) {
        return false;
    }

    // Check that exactly one item is in_progress
    return hasOneInProgress(todos);
}

bool TodoWriteTool::areAllCompleted(const std::vector<TodoItem>& todos) const {
    for (const auto& todo : todos) {
        if (todo.status != "completed") {
            return false;
        }
    }
    return !todos.empty();
}

bool TodoWriteTool::hasOneInProgress(const std::vector<TodoItem>& todos) const {
    int inProgressCount = 0;
    for (const auto& todo : todos) {
        if (todo.status == "in_progress") {
            inProgressCount++;
        }
    }
    return inProgressCount == 1;
}

} // namespace agent_engine
