#include "agent_engine/tools/agent_tool.h"
#include "agent_engine/core/types.h"
#include "utils/logger.h"
#include <nlohmann/json.hpp>
#include <sstream>
#include <fstream>
#include <stdexcept>
#include <random>
#include <chrono>

namespace agent_engine {

// Static member initialization
std::unordered_map<std::string, AgentDefinition> AgentTool::s_agent_registry;
std::mutex AgentTool::s_registry_mutex;

const char* AgentTool::GENERAL_PURPOSE_AGENT = "general-purpose";
const char* AgentTool::CODE_REVIEW_AGENT = "code-review";
const char* AgentTool::EXPLORE_AGENT = "explore";

// ============================================================================
// Constructor/Destructor
// ============================================================================

AgentTool::AgentTool() {
    // Register built-in agent types if not already registered
    std::lock_guard<std::mutex> lock(s_registry_mutex);
    if (s_agent_registry.empty()) {
        // General purpose agent
        AgentDefinition generalPurpose;
        generalPurpose.agent_type = GENERAL_PURPOSE_AGENT;
        generalPurpose.name = "General Purpose";
        generalPurpose.description = "General purpose agent for various tasks";
        generalPurpose.system_prompt = R"(You are a helpful AI assistant with expertise in software engineering.
You can help with coding tasks, debugging, architecture design, and more.
Be thorough in your analysis and provide clear, actionable responses.)";
        generalPurpose.model = "";  // Use default
        generalPurpose.source = "built-in";
        generalPurpose.background = false;
        generalPurpose.isolation = "";
        s_agent_registry[GENERAL_PURPOSE_AGENT] = generalPurpose;

        // Code review agent
        AgentDefinition codeReview;
        codeReview.agent_type = CODE_REVIEW_AGENT;
        codeReview.name = "Code Review";
        codeReview.description = "Specialized agent for code review and analysis";
        codeReview.system_prompt = R"(You are an expert code reviewer. Your task is to:
1. Analyze the code for correctness, security, and best practices
2. Identify potential bugs, edge cases, and performance issues
3. Check for adherence to coding standards and patterns
4. Provide constructive feedback with specific suggestions
5. Flag any security vulnerabilities or OWASP top 10 issues

Be thorough but respectful. Focus on issues that matter.)";
        codeReview.model = "";
        codeReview.source = "built-in";
        codeReview.background = false;
        codeReview.isolation = "";
        s_agent_registry[CODE_REVIEW_AGENT] = codeReview;

        // Explore agent
        AgentDefinition explore;
        explore.agent_type = EXPLORE_AGENT;
        explore.name = "Explore";
        explore.description = "Fast read-only search agent for codebase exploration";
        explore.system_prompt = R"(You are a code exploration specialist. Your task is to:
1. Quickly find files, symbols, and patterns in the codebase
2. Use efficient search tools (grep, find) rather than reading full files
3. Provide concise answers with file locations and line numbers
4. Focus on "where is X defined / which files reference Y" questions
5. Do NOT do code review, design-doc auditing, or cross-file consistency checks

Be efficient - use targeted searches rather than broad exploration.)";
        explore.model = "";  // Prefer faster model
        explore.source = "built-in";
        explore.background = false;
        explore.isolation = "";
        s_agent_registry[EXPLORE_AGENT] = explore;

        LOG_INFO("AgentEngine", "AgentTool: Registered built-in agent types");
    }
}

// ============================================================================
// Tool Interface
// ============================================================================

Tool::Info AgentTool::getInfo() const {
    Info info;
    info.name = "Agent";
    info.description = "Launch a new agent to perform a task. Supports specialized agent types for different tasks.";
    info.input_schema = R"json({
        "type": "object",
        "properties": {
            "description": {
                "type": "string",
                "description": "A short (3-5 word) description of the task"
            },
            "prompt": {
                "type": "string",
                "description": "The task for the agent to perform"
            },
            "subagent_type": {
                "type": "string",
                "description": "The type of specialized agent to use",
                "enum": ["general-purpose", "code-review", "explore"]
            },
            "model": {
                "type": "string",
                "description": "Optional model override (e.g., 'sonnet', 'opus', 'haiku')"
            },
            "run_in_background": {
                "type": "boolean",
                "description": "Set to true to run this agent in the background"
            }
        },
        "required": ["description", "prompt"]
    })json";
    info.required_permission = PermissionLevel::SAFE;
    info.requires_user_confirmation = false;
    return info;
}

Future<ToolResult> AgentTool::execute(const std::string& input_json) {
    Future<ToolResult> future;

    ToolResult result;
    result.success = false;
    result.tool_name = "Agent";

    try {
        // Parse input JSON
        nlohmann::json input = nlohmann::json::parse(input_json);

        // Extract parameters
        std::string description = input.value("description", "");
        std::string prompt = input.value("prompt", "");
        std::string subagentType = input.value("subagent_type", GENERAL_PURPOSE_AGENT);
        std::string model = input.value("model", "");
        bool run_in_background = input.value("run_in_background", false);

        // Validate required parameters
        if (description.empty() || prompt.empty()) {
            result.success = false;
            result.error_message = "Missing required parameters: 'description' and 'prompt' are required";
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        // Check if subagent executor is bound
        if (!m_subagentExecutor) {
            result.success = false;
            result.error_message = "AgentTool has no subagent executor bound.";
            result.result = result.error_message;
            future.set(result);
            return future;
        }

        LOG_INFO("AgentEngine", "AgentTool: Launching agent - type: " << subagentType
            << ", description: " << description
            << ", background: " << run_in_background);

        // Execute based on mode
        if (run_in_background) {
            result = executeBackground(subagentType, prompt, description, model);
        } else {
            result = executeSync(subagentType, prompt, description, model);
        }

    } catch (const nlohmann::json::parse_error& e) {
        result.success = false;
        result.error_message = "JSON parse error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "AgentTool: " << result.error_message);
    } catch (const std::exception& e) {
        result.success = false;
        result.error_message = "Error: " + std::string(e.what());
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "AgentTool: " << result.error_message);
    }

    future.set(result);
    return future;
}

// ============================================================================
// Agent Registry
// ============================================================================

void AgentTool::registerAgentType(const AgentDefinition& agent) {
    std::lock_guard<std::mutex> lock(s_registry_mutex);
    s_agent_registry[agent.agent_type] = agent;
    LOG_INFO("AgentEngine", "AgentTool: Registered agent type: " << agent.agent_type);
}

std::vector<std::string> AgentTool::getRegisteredAgentTypes() {
    std::lock_guard<std::mutex> lock(s_registry_mutex);
    std::vector<std::string> types;
    for (const auto& pair : s_agent_registry) {
        types.push_back(pair.first);
    }
    return types;
}

AgentDefinition* AgentTool::getAgentDefinition(const std::string& agent_type) {
    std::lock_guard<std::mutex> lock(s_registry_mutex);
    auto it = s_agent_registry.find(agent_type);
    if (it != s_agent_registry.end()) {
        return &it->second;
    }
    return nullptr;
}

// ============================================================================
// Execution Methods
// ============================================================================

ToolResult AgentTool::executeSync(
    const std::string& agent_type,
    const std::string& prompt,
    const std::string& description,
    const std::string& model
) {
    ToolResult result;
    result.tool_name = "Agent";
    result.success = false;

    // Verify the requested agent type is known to the registry.
    AgentDefinition* agentDef = getAgentDefinition(agent_type);
    if (!agentDef) {
        result.error_message = "Agent type '" + agent_type + "' not found. Available types: " +
                      getRegisteredTypesString();
        result.result = result.error_message;
        return result;
    }

    LOG_INFO("AgentEngine", "AgentTool: Executing agent '" << agent_type << "' synchronously");

    // Build the subagent request. The executor is responsible for applying
    // the agent definition (e.g. its system prompt) to the underlying runtime.
    SubagentRequest request;
    request.agentType = agent_type;
    request.description = description;
    request.prompt = prompt;
    request.model = model;
    request.timeout = std::chrono::milliseconds(300000);

    if (!m_subagentExecutor) {
        result.error_message = "AgentTool has no subagent executor bound.";
        result.result = result.error_message;
        return result;
    }

    std::shared_ptr<ISubagentExecution> execution =
        m_subagentExecutor->start(request);
    if (!execution) {
        result.error_message = "Subagent executor failed to start agent '" + agent_type + "'.";
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "AgentTool: " << result.error_message);
        return result;
    }

    SubagentResult subResult = execution->wait(request.timeout);

    if (subResult.success) {
        result.success = true;
        result.result = subResult.content;
        LOG_INFO("AgentEngine", "AgentTool: Agent '" << agent_type << "' completed successfully");
    } else {
        result.success = false;
        result.error_message = subResult.error.empty()
            ? ("Agent execution failed for type '" + agent_type + "'.")
            : subResult.error;
        result.result = result.error_message;
        LOG_ERROR("AgentEngine", "AgentTool: " << result.error_message);
    }

    return result;
}

ToolResult AgentTool::executeBackground(
    const std::string& agent_type,
    const std::string& prompt,
    const std::string& description,
    const std::string& model
) {
    ToolResult result;
    result.success = false;
    result.tool_name = "Agent";

    // For now, background execution is not fully implemented
    // We'll execute synchronously but return async-style response
    result.success = false;
    result.error_message = "Background execution not yet fully implemented. Use run_in_background=false.";
    result.result = result.error_message;
    LOG_WARN("AgentEngine", "AgentTool: " << result.error_message);

    return result;

    // TODO: Implement full background execution with:
    // - Task queue
    // - Worker threads
    // - Progress tracking
    // - Output file management
}

// ============================================================================
// Helper Methods
// ============================================================================

std::string AgentTool::buildAgentSystemPrompt(const AgentDefinition& agent) const {
    std::ostringstream prompt;

    prompt << "# " << agent.name << " Agent\n\n";
    prompt << agent.system_prompt << "\n\n";

    // Add task context instructions
    prompt << "## Task Execution\n\n";
    prompt << "When executing tasks:\n";
    prompt << "1. Understand the user's request fully before acting\n";
    prompt << "2. Use available tools effectively\n";
    prompt << "3. Provide clear, concise responses\n";
    prompt << "4. Ask for clarification if needed\n";

    return prompt.str();
}

std::string AgentTool::getRegisteredTypesString() const {
    auto types = getRegisteredAgentTypes();
    if (types.empty()) {
        return "none";
    }

    std::ostringstream oss;
    for (size_t i = 0; i < types.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << types[i];
    }
    return oss.str();
}

void AgentTool::setSubagentExecutor(std::shared_ptr<ISubagentExecutor> executor) {
    m_subagentExecutor = std::move(executor);
}

} // namespace agent_engine
