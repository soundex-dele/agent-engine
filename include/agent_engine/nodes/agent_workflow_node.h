#ifndef AGENT_WORKFLOW_NODES_AGENT_WORKFLOW_NODE_H
#define AGENT_WORKFLOW_NODES_AGENT_WORKFLOW_NODE_H

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include "core/graph_node.h"  // graphflow::core::GraphNode (replaces PublishSubscribeNode)
#include "core/blackboard.h"
#include "engine/node_config.h"  // graphflow::engine::NodeConfig
#include "agent_engine/agent_config.h"
#include "agent_engine/runtime/agent_events.h"   // AgentEvent, WorkflowPublicEvent, AgentWorkflowTopics
#include "agent_engine/runtime/agent_execution_gate.h"
#include "agent_engine/runtime/agent_runtime_context.h"
#include "agent_engine/runtime/agent_session_state.h"

namespace agent_engine {

// ============================================================================
// AgentWorkflowNode
// ============================================================================
//
// Common native node base for the agent-workflow runtime. Derives from
// graphflow::core::GraphNode (which derives from Lifecycle) so the
// JsonGraphBuilder can create and wire instances from the authoritative JSON
// graph. Shared resources (config, session, gate, dependencies) are
// owned by the injected AgentRuntimeContext and accessed via typed accessors.
//
// Lifecycle: GraphFlow's Lifecycle base owns idempotent init/start/stop/release
// (non-virtual template methods) + m_state. Subclasses override the do*
// virtuals. doInit() calls subscribeInputs() to wire per-edge (or main-bus
// ingress) subscriptions. Output edges are emitted via publishEdge(); public
// AgentEvents via publishPublic(); failures via publishFailure().
class AgentWorkflowNode : public graphflow::core::GraphNode {
public:
    AgentWorkflowNode(std::string name, graphflow::core::EventBus* bus,
                      graphflow::core::Blackboard* blackboard,
                      std::shared_ptr<AgentRuntimeContext> context);

protected:
    bool doInit() override;
    bool doStart() override;
    void doStop() override;
    void doRelease() override;

    // Publish an edge event to every matching output pub-edge. Matching is by
    // dataType label AND condition route: the main flow advances on edges with
    // an empty condition; branch routes (final/error/snapshot) match edges
    // whose condition equals `condition`. Each matching edge receives its own
    // copy on its own per-edge EventBus under the edge's topic. If no output
    // edge matches, the publish is silently a no-op (optional-output
    // semantics): a missing output edge is not a configuration failure, so the
    // main flow can advance via FlowToken even before every edge is wired.
    template <typename Evt>
    void publishEdge(std::string_view dataType, Evt event,
                     std::string_view condition = "") {
        for (const auto& edge : getPubEdges()) {
            if (edge.dataType() == dataType && edge.eventBus() &&
                edge.condition() == condition) {
                edge.eventBus()->publish<Evt>(edge.name(), Evt(event));
            }
        }
    }

    // Publish a public AgentEvent wrapped in WorkflowPublicEvent on the
    // main EventBus under the given workflow.* topic.
    void publishPublic(std::string_view topic, AgentEvent event);

    // Route a terminal failure: store the error on the turn flow context and
    // advance the error branch edge with a lightweight FlowToken carrying
    // condition="error". ErrorNode pulls the error from the flow context.
    // Subject to optional-output semantics — publishing to zero consumers is
    // a silent no-op.
    void publishFailure(AgentError error, std::uint64_t generation);

    // Pure virtual: each subclass wires its input subscriptions here.
    virtual bool subscribeInputs() = 0;

    AgentRuntimeContext& context() { return *m_context; }
    AgentSessionState& session() { return m_context->session(); }
    const AgentConfig& config() { return m_context->config(); }
    AgentExecutionGate& gate() { return m_context->executionGate(); }
    // Claw runtime dependencies (LLM/skills/permissions/tools/orchestrator/
    // subagents/transcripts). Nodes reach services exclusively through this.
    AgentRuntimeDependencies& dependencies() { return m_context->dependencies(); }

private:
    std::shared_ptr<AgentRuntimeContext> m_context;
    bool m_subscribed = false;  // guards subscribeInputs() against re-entry across reload
};

// Checked conversion: extracts the AgentRuntimeContext from a NodeConfig.
// Throws AgentWorkflowException if the config carries no typed context.
std::shared_ptr<AgentRuntimeContext> requireAgentRuntimeContext(
    const graphflow::engine::NodeConfig& config);

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_NODES_AGENT_WORKFLOW_NODE_H
