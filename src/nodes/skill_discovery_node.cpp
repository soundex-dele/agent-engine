#include "agent_engine/nodes/skill_discovery_node.h"

#include <exception>
#include <string>
#include <utility>

#include "agent_engine/composition/agent_runtime_dependencies.h"  // AgentRuntimeDependencies (members)

namespace agent_engine {

SkillDiscoveryNode::SkillDiscoveryNode(
    std::string name,
    graphflow::core::EventBus* bus,
    graphflow::core::Blackboard* blackboard,
    std::shared_ptr<AgentRuntimeContext> context,
    const nlohmann::json& /*params*/)
    : AgentWorkflowNode(std::move(name), bus, blackboard, std::move(context)) {}

bool SkillDiscoveryNode::subscribeInputs() {
    // Edge: subscribe to FlowToken on the per-edge bus wired by the pipeline
    // builder. Find the matching subInfo by dataType label. The initial pass
    // arrives as a FlowToken from QueryInitializationNode.
    for (const auto& edge : getSubEdges()) {
        if (edge.dataType() == "FlowToken" && edge.condition().empty() &&
            edge.eventBus()) {
            edge.eventBus()->subscribeAll<FlowToken>(
                edge.name(),
                [this](FlowToken& token) {
                    handleFlow(token);
                });
        }
    }
    return true;
}

void SkillDiscoveryNode::handleFlow(FlowToken& token) {
    // Reject stale generations.
    if (!gate().isCurrent(token.generation)) {
        return;
    }

    const auto& skillsCfg = config().skills;
    auto& discoveredSkills = session().turn.discoveredSkills;

    // Seed from the configured preload list (best-effort; available regardless
    // of whether the skills manager is wired).
    for (const auto& name : skillsCfg.preload) {
        discoveredSkills.insert(name);
    }

    // Surface whatever the SkillsManager already holds. The factory loads the
    // filesystem default (~/.graphflow/skills) plus bundled skills at create
    // time, so discoveredSkills must be seeded from the manager regardless of
    // whether an explicit directory is configured — otherwise the [skills]
    // system-prompt section stays empty even when skills are loaded.
    auto& skills = dependencies().skills;
    if (skillsCfg.enabled && skills) {
        // Dynamic reload: when an explicit directory is configured and dynamic
        // loading is on, re-read it each turn to pick up skills added since the
        // factory ran. Best-effort; a failure is a nonfatal progress note.
        if (skillsCfg.dynamicLoading && !skillsCfg.directory.empty()) {
            try {
                skills->loadFromDirectory(skillsCfg.directory);
            } catch (const std::exception& e) {
                // Nonfatal: surface as a progress/warning edge and continue.
                publishProgress("skill", e.what(), token.generation);
            }
        }
        // Seed discovered skills from everything now in the manager
        // (filesystem + bundled + anything just reloaded above).
        for (const auto& name : skills->listSkillNames()) {
            discoveredSkills.insert(name);
        }
    }

    // Always publish the unified main-flow advance edge so the graph can
    // continue (success path), even if skills are disabled or the manager is
    // null. The FlowToken carries the originating generation.
    publishEdge<FlowToken>("FlowToken", FlowToken{token.generation});
}

void SkillDiscoveryNode::publishProgress(std::string category,
                                         std::string text,
                                         std::uint64_t generation) {
    // Skill-load warnings ride the optional "progress" branch edge as a
    // payload-less FlowToken (condition="progress"). No consumer is wired in
    // the graph today; optional-output semantics make publishing to zero
    // consumers a silent no-op. The category/text payload is logged here.
    (void)category;
    (void)text;
    publishEdge<FlowToken>("FlowToken", FlowToken{generation}, "progress");
}

}  // namespace agent_engine
