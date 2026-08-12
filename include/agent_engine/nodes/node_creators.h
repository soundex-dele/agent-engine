#ifndef AGENT_WORKFLOW_NODES_NODE_CREATORS_H
#define AGENT_WORKFLOW_NODES_NODE_CREATORS_H

namespace graphflow { namespace engine { class GraphEngine; } }

namespace agent_engine {

// Registers the agent-workflow node class names with the given GraphEngine's
// instance-level NodeFactory (NOT a process-wide singleton). Called by
// AgentWorkflow::initialize() after constructing the engine, before
// loadFromJson(). The registered creators construct real node instances via
// the AgentNodeCreator template.
void registerAgentWorkflowNodeClasses(graphflow::engine::GraphEngine& engine);

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_NODE_CREATORS_H
