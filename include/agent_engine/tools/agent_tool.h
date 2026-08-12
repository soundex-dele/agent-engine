#ifndef AGENT_ENGINE_TOOLS_AGENT_TOOL_H
#define AGENT_ENGINE_TOOLS_AGENT_TOOL_H

#include "tool_manager.h"
#include "agent_engine/core/types.h"
#include "agent_engine/tools/subagent_executor.h"
#include <string>
#include <memory>
#include <unordered_map>

namespace agent_engine {

/**
 * @brief Agent definition configuration
 */
struct AgentDefinition {
    std::string agent_type;
    std::string name;
    std::string description;
    std::string system_prompt;
    std::string model;
    std::string source;  // "built-in" or path to agent file
    bool background;
    std::string isolation;  // "worktree" or empty
};

/**
 * @brief Tool for launching subagents
 *
 * Following TypeScript AgentTool pattern from Claude Code.
 * Enables multi-agent delegation with specialized agent types.
 *
 * Features:
 * - Launch subagents with specific prompts
 * - Support for specialized agent types (code-review, explore, general-purpose)
 * - Synchronous and background execution modes
 * - Agent isolation via worktrees
 */
class AgentTool : public Tool {
public:
    AgentTool();
    ~AgentTool() override = default;

    /**
     * @brief Get tool information
     */
    Info getInfo() const override;

    /**
     * @brief Execute the tool
     * @param input_json JSON input containing prompt and options
     * @return Future with tool result
     */
    Future<ToolResult> execute(const std::string& input_json) override;

    /**
     * @brief Register an agent definition
     * @param agent Agent definition
     */
    static void registerAgentType(const AgentDefinition& agent);

    /**
     * @brief Get all registered agent types
     */
    static std::vector<std::string> getRegisteredAgentTypes();

    /**
     * @brief Set the subagent executor for agent execution
     * @param executor Subagent executor instance
     */
    void setSubagentExecutor(std::shared_ptr<ISubagentExecutor> executor);

private:
    /**
     * @brief Execute agent synchronously
     * @param agent_type Type of agent to use
     * @param prompt Task prompt
     * @param description Task description
     * @param model Optional model override
     * @return Tool result with agent output
     */
    ToolResult executeSync(
        const std::string& agent_type,
        const std::string& prompt,
        const std::string& description,
        const std::string& model
    );

    /**
     * @brief Execute agent in background
     * @param agent_type Type of agent to use
     * @param prompt Task prompt
     * @param description Task description
     * @param model Optional model override
     * @return Tool result with task ID
     */
    ToolResult executeBackground(
        const std::string& agent_type,
        const std::string& prompt,
        const std::string& description,
        const std::string& model
    );

    /**
     * @brief Get agent definition by type
     * @param agent_type Agent type identifier
     * @return Agent definition or nullptr if not found
     */
    static AgentDefinition* getAgentDefinition(const std::string& agent_type);

    /**
     * @brief Build system prompt for agent
     * @param agent Agent definition
     * @return System prompt string
     */
    std::string buildAgentSystemPrompt(const AgentDefinition& agent) const;

    /**
     * @brief Get registered agent types as a comma-separated string
     * @return String of agent types
     */
    std::string getRegisteredTypesString() const;

    std::shared_ptr<ISubagentExecutor> m_subagentExecutor;

    // Static registry of agent definitions
    static std::unordered_map<std::string, AgentDefinition> s_agent_registry;
    static std::mutex s_registry_mutex;

    // Built-in agent types
    static const char* GENERAL_PURPOSE_AGENT;
    static const char* CODE_REVIEW_AGENT;
    static const char* EXPLORE_AGENT;
};

} // namespace agent_engine

#endif // AGENT_ENGINE_TOOLS_AGENT_TOOL_H
