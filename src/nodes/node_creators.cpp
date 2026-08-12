#include "agent_engine/nodes/node_creators.h"

#include <memory>
#include <stdexcept>
#include <utility>

#include "engine/graph_engine.h"  // graphflow::engine::GraphEngine
#include "core/graph_node.h"      // graphflow::core::GraphNode
#include "engine/node_config.h"   // graphflow::engine::NodeConfig
#include "agent_engine/nodes/agent_workflow_node.h"
#include "agent_engine/nodes/assistant_dispatch_node.h"
#include "agent_engine/nodes/auto_compact_node.h"
#include "agent_engine/nodes/claw_llm_node.h"
#include "agent_engine/nodes/error_node.h"
#include "agent_engine/nodes/final_response_node.h"
#include "agent_engine/nodes/function_result_clearing_node.h"
#include "agent_engine/nodes/history_trim_node.h"
#include "agent_engine/nodes/query_initialization_node.h"
#include "agent_engine/nodes/skill_discovery_node.h"
#include "agent_engine/nodes/system_prompt_assembly_node.h"
#include "agent_engine/nodes/tool_handling_node.h"
#include "agent_engine/nodes/transcript_persistence_node.h"
#include "agent_engine/nodes/user_input_node.h"

namespace agent_engine {

namespace {

// Stateless Creator template: constructs a real AgentWorkflowNode subclass
// from a NodeConfig. Throws std::invalid_argument when the config is missing
// the EventBus, Blackboard, or nodeName.
template <typename NodeT>
class AgentNodeCreator final : public graphflow::engine::NodeCreator {
public:
    std::shared_ptr<graphflow::core::GraphNode> createNode(
        const graphflow::engine::NodeConfig& config) override {
        if (!config.eventBus || !config.blackboard || config.nodeName.empty()) {
            throw std::invalid_argument(
                "agent node requires EventBus, Blackboard, and nodeName");
        }
        return std::make_shared<NodeT>(
            config.nodeName,
            config.eventBus,
            config.blackboard,
            requireAgentRuntimeContext(config),
            config.params);
    }
};

}  // namespace

// Register all 13 agent-workflow node classes with the given engine's
// instance-level NodeFactory. GraphEngine::registerCreator delegates to its
// owned NodeFactory (thread-safe via internal mutex); same-name registration
// overwrites the previous and logs.
void registerAgentWorkflowNodeClasses(graphflow::engine::GraphEngine& engine) {
    engine.registerCreator("AgentUserInputNode",
        std::make_shared<AgentNodeCreator<UserInputNode>>());
    engine.registerCreator("AgentQueryInitializationNode",
        std::make_shared<AgentNodeCreator<QueryInitializationNode>>());
    engine.registerCreator("AgentSkillDiscoveryNode",
        std::make_shared<AgentNodeCreator<SkillDiscoveryNode>>());
    engine.registerCreator("AgentHistoryTrimNode",
        std::make_shared<AgentNodeCreator<HistoryTrimNode>>());
    engine.registerCreator("AgentAutoCompactNode",
        std::make_shared<AgentNodeCreator<AutoCompactNode>>());
    engine.registerCreator("AgentFunctionResultClearingNode",
        std::make_shared<AgentNodeCreator<FunctionResultClearingNode>>());
    engine.registerCreator("AgentSystemPromptAssemblyNode",
        std::make_shared<AgentNodeCreator<SystemPromptAssemblyNode>>());
    engine.registerCreator("AgentClawLLMNode",
        std::make_shared<AgentNodeCreator<ClawLLMNode>>());
    engine.registerCreator("AgentAssistantDispatchNode",
        std::make_shared<AgentNodeCreator<AssistantDispatchNode>>());
    engine.registerCreator("AgentToolHandlingNode",
        std::make_shared<AgentNodeCreator<ToolHandlingNode>>());
    engine.registerCreator("AgentFinalResponseNode",
        std::make_shared<AgentNodeCreator<FinalResponseNode>>());
    engine.registerCreator("AgentErrorNode",
        std::make_shared<AgentNodeCreator<ErrorNode>>());
    engine.registerCreator("AgentTranscriptPersistenceNode",
        std::make_shared<AgentNodeCreator<TranscriptPersistenceNode>>());
}

}  // namespace agent_engine
