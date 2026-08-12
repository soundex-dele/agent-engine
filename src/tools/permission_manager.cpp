#include "agent_engine/tools/permission_manager.h"
#include "utils/logger.h"

namespace agent_engine {

PermissionManager::PermissionManager() {
    // Tool permissions are now automatically registered when tools are registered with ToolManager
    LOG_INFO("AgentEngine", "PermissionManager initialized");
}

PermissionManager::PermissionResult PermissionManager::checkPermission(
    const std::string& tool_name) const {

    std::lock_guard<std::mutex> lock(m_mutex);

    // Bypass mode for testing
    if (m_bypassMode) {
        LOG_INFO("AgentEngine", "PermissionManager: Bypass mode enabled, allowing tool: " << tool_name);
        return PermissionResult::ALLOW;
    }

    // Find the tool rule
    auto it = m_rules.find(tool_name);
    if (it == m_rules.end()) {
        // Tool not registered, use default level
        LOG_INFO("AgentEngine", "PermissionManager: Tool '" << tool_name << "' not registered, checking default level");
        if (m_defaultLevel == PermissionLevel::SAFE) {
            return PermissionResult::ALLOW;
        } else {
            return PermissionResult::PROMPT_USER;
        }
    }

    const PermissionRule& rule = it->second;

    // Check always_allow flag
    if (rule.always_allow) {
        LOG_INFO("AgentEngine", "PermissionManager: Tool '" << tool_name << "' has always_allow enabled");
        return PermissionResult::ALLOW;
    }

    // Check permission level
    switch (rule.level) {
        case PermissionLevel::SAFE:
            LOG_INFO("AgentEngine", "PermissionManager: Tool '" << tool_name << "' is SAFE, allowing");
            return PermissionResult::ALLOW;

        case PermissionLevel::READ_WRITE:
        case PermissionLevel::EXECUTION:
        case PermissionLevel::NETWORK:
            LOG_INFO("AgentEngine", "PermissionManager: Tool '" << tool_name << "' requires user confirmation");
            return PermissionResult::PROMPT_USER;

        case PermissionLevel::DANGEROUS:
            LOG_INFO("AgentEngine", "PermissionManager: Tool '" << tool_name << "' is DANGEROUS, requiring special confirmation");
            return PermissionResult::PROMPT_USER;

        default:
            LOG_ERROR("AgentEngine", "PermissionManager: Unknown permission level for tool '" << tool_name << "'");
            return PermissionResult::DENY;
    }
}

void PermissionManager::setRule(const std::string& tool_name, const PermissionRule& rule) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_rules[tool_name] = rule;
    LOG_INFO("AgentEngine", "PermissionManager: Set rule for tool '" << tool_name << "'");
}

PermissionManager::PermissionRule PermissionManager::getRule(const std::string& tool_name) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_rules.find(tool_name);
    if (it != m_rules.end()) {
        return it->second;
    }

    // Return default rule if tool not found
    PermissionRule defaultRule;
    defaultRule.level = m_defaultLevel;
    return defaultRule;
}

void PermissionManager::setDefaultPermissionLevel(PermissionLevel level) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_defaultLevel = level;
    LOG_INFO("AgentEngine", "PermissionManager: Set default permission level to " << static_cast<int>(level));
}

void PermissionManager::setBypassMode(bool bypass) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_bypassMode = bypass;
    LOG_INFO("AgentEngine", "PermissionManager: Bypass mode " << (bypass ? "enabled" : "disabled"));
}

bool PermissionManager::isBypassMode() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_bypassMode;
}

void PermissionManager::registerTool(const std::string& tool_name, PermissionLevel level) {
    std::lock_guard<std::mutex> lock(m_mutex);

    PermissionRule rule;
    rule.level = level;
    rule.always_allow = false;

    m_rules[tool_name] = rule;
    LOG_INFO("AgentEngine", "PermissionManager: Registered tool '" << tool_name << "' with level " << static_cast<int>(level));
}

void PermissionManager::unregisterTool(const std::string& tool_name) {
    std::lock_guard<std::mutex> lock(m_mutex);
    auto it = m_rules.find(tool_name);
    if (it != m_rules.end()) {
        m_rules.erase(it);
        LOG_INFO("AgentEngine", "PermissionManager: Unregistered tool '" << tool_name << "'");
    } else {
        LOG_ERROR("AgentEngine", "PermissionManager: Cannot unregister tool '" << tool_name << "', not found");
    }
}

} // namespace agent_engine
