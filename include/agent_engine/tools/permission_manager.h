#ifndef AGENT_ENGINE_TOOLS_PERMISSION_MANAGER_H
#define AGENT_ENGINE_TOOLS_PERMISSION_MANAGER_H

#include "agent_engine/core/types.h"
#include <string>
#include <unordered_map>
#include <mutex>

namespace agent_engine {

class PermissionManager {
public:
    enum class PermissionResult {
        ALLOW,
        DENY,
        PROMPT_USER
    };

    struct PermissionRule {
        PermissionLevel level;
        bool always_allow = false;
    };

    PermissionManager();
    ~PermissionManager() = default;

    // Check permission for a tool
    PermissionResult checkPermission(const std::string& tool_name) const;

    // Set rule for a specific tool
    void setRule(const std::string& tool_name, const PermissionRule& rule);

    // Get rule for a tool
    PermissionRule getRule(const std::string& tool_name) const;

    // Set default permission level for new tools
    void setDefaultPermissionLevel(PermissionLevel level);

    // Bypass mode (for testing)
    void setBypassMode(bool bypass);
    bool isBypassMode() const;

    // Register tool with default level
    void registerTool(const std::string& tool_name, PermissionLevel level);

    // Unregister tool
    void unregisterTool(const std::string& tool_name);

private:
    mutable std::mutex m_mutex;
    std::unordered_map<std::string, PermissionRule> m_rules;
    PermissionLevel m_defaultLevel = PermissionLevel::SAFE;
    bool m_bypassMode = false;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_PERMISSION_MANAGER_H
