#ifndef AGENT_WORKFLOW_NODES_SKILL_DISCOVERY_NODE_H
#define AGENT_WORKFLOW_NODES_SKILL_DISCOVERY_NODE_H

#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

#include "agent_engine/nodes/agent_workflow_node.h"

namespace agent_engine {

// Discovers and prepares skills for the current turn. On each FlowToken edge
// event:
//   - If config.skills is enabled with dynamic loading and a non-empty
//     directory, attempts to load skills from that directory (best-effort;
//     failures are surfaced as a nonfatal condition="progress" FlowToken edge rather
//     than terminating the workflow).
//   - Merges preload + discovered skill names into the turn's discoveredSkills
//     set.
//   - Always emits a FlowToken edge so the graph can continue, even when
//     skills are disabled or the skills manager is not wired.
//
// Subscribes to the "FlowToken" label on its input edge (the initial pass
// arrives as a FlowToken from QueryInitializationNode).
class SkillDiscoveryNode : public AgentWorkflowNode {
public:
    SkillDiscoveryNode(std::string name, graphflow::core::EventBus* bus,
                       graphflow::core::Blackboard* blackboard,
                       std::shared_ptr<AgentRuntimeContext> context,
                       const nlohmann::json& params = {});

    bool subscribeInputs() override;

private:
    void handleFlow(FlowToken& token);
    void publishProgress(std::string category, std::string text,
                         std::uint64_t generation);
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_SKILL_DISCOVERY_NODE_H
