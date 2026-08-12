#include "agent_engine/tools/tool_manager.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <thread>

namespace agent_engine {

using json = nlohmann::json;

ToolManager::ToolManager(std::shared_ptr<PermissionManager> permissionMgr)
    : m_permissionMgr(permissionMgr) {
    LOG_INFO("AgentEngine", "[ToolManager] Initialized");
}

void ToolManager::registerTool(const std::string& name, ToolCreateFunc factory,
                                std::optional<PermissionLevel> override_permission) {
    // 创建临时实例获取权限
    auto tempTool = factory();
    PermissionLevel permission = override_permission.has_value()
        ? *override_permission
        : tempTool->getInfo().required_permission;

    std::lock_guard<std::mutex> lock(m_mutex);

    // 创建实际实例
    m_tools[name] = std::shared_ptr<Tool>(factory());

    // 自动注册权限
    m_permissionMgr->registerTool(name, permission);

    LOG_INFO("AgentEngine", "[ToolManager] Registered tool: " << name << " with permission level: " << static_cast<int>(permission));
}

void ToolManager::registerTool(const std::string& name, std::unique_ptr<Tool> tool,
                                std::optional<PermissionLevel> override_permission) {
    // 获取权限信息
    PermissionLevel permission = override_permission.has_value()
        ? *override_permission
        : tool->getInfo().required_permission;

    std::lock_guard<std::mutex> lock(m_mutex);

    // 注册工具
    m_tools[name] = std::shared_ptr<Tool>(std::move(tool));

    // 自动注册权限
    m_permissionMgr->registerTool(name, permission);

    LOG_INFO("AgentEngine", "[ToolManager] Registered tool: " << name << " with permission level: " << static_cast<int>(permission));
}

Future<ToolResult> ToolManager::execute(const std::string& name,
                                        const std::string& input_json) {
    return execute(name, input_json, ToolExecutionContext{});
}

Future<ToolResult> ToolManager::execute(
    const std::string& name,
    const std::string& input_json,
    const ToolExecutionContext& context) {
    auto future = std::make_shared<Future<ToolResult>>();

    // Check permission first
    auto permResult = m_permissionMgr->checkPermission(name);
    if (permResult == PermissionManager::PermissionResult::DENY ||
        (permResult == PermissionManager::PermissionResult::PROMPT_USER &&
         !context.permission_granted)) {
        ToolResult result;
        result.success = false;
        result.error_message = permResult == PermissionManager::PermissionResult::DENY
            ? "Permission denied for tool: " + name
            : "Permission required for tool: " + name;
        future->set(result);
        return std::move(*future);
    }

    // Find tool
    std::shared_ptr<Tool> tool;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto it = m_tools.find(name);
        if (it == m_tools.end()) {
            ToolResult result;
            result.success = false;
            result.error_message = "Tool not found: " + name;
            future->set(result);
            return std::move(*future);
        }
        tool = it->second;
    }

    // Execute tool (synchronous - tools manage their own async if needed)
    try {
        auto result = tool->executeWithContext(input_json, context).get();
        result.tool_name = name;
        future->set(result);
    } catch (const std::exception& e) {
        ToolResult errResult;
        errResult.tool_name = name;
        errResult.success = false;
        errResult.error_message = std::string("Tool execution error: ") + e.what();
        future->set(errResult);
    }

    return std::move(*future);
}

Tool::Info ToolManager::getToolInfo(const std::string& name) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_tools.find(name);
    if (it != m_tools.end()) {
        return it->second->getInfo();
    }
    return Tool::Info();
}

std::vector<Tool::Info> ToolManager::listTools() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<Tool::Info> infos;
    infos.reserve(m_tools.size());
    for (const auto& pair : m_tools) {
        infos.push_back(pair.second->getInfo());
    }
    return infos;
}

std::vector<ToolDefinition> ToolManager::toDefinitions() const {
    // `Tool::Info::input_schema` is a JSON-schema STRING; claw
    // `ToolDefinition::input_schema` is a parsed nlohmann::json, so parse
    // best-effort (an empty/unparseable schema yields an empty object, which
    // the provider treats as "no schema").
    std::vector<ToolDefinition> out;
    for (const auto& info : listTools()) {
        ToolDefinition def;
        def.name = info.name;
        def.description = info.description;
        if (!info.input_schema.empty()) {
            try {
                def.input_schema = nlohmann::json::parse(info.input_schema);
            } catch (const nlohmann::json::parse_error&) {
                def.input_schema = nlohmann::json::object();
            }
        } else {
            def.input_schema = nlohmann::json::object();
        }
        out.push_back(std::move(def));
    }
    return out;
}

std::shared_ptr<Tool> ToolManager::getTool(const std::string& name) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_tools.find(name);
    if (it != m_tools.end()) {
        return it->second;
    }
    return nullptr;
}

bool ToolManager::hasTool(const std::string& name) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_tools.find(name) != m_tools.end();
}

} // namespace agent_engine
