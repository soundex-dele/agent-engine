#ifndef AGENT_WORKFLOW_RUNTIME_AGENT_RUNTIME_CONTEXT_H
#define AGENT_WORKFLOW_RUNTIME_AGENT_RUNTIME_CONTEXT_H

#include <memory>

#include "core/node_runtime_context.h"  // graphflow::core::NodeRuntimeContext
#include "agent_engine/agent_config.h"
#include "agent_engine/runtime/agent_execution_gate.h"
#include "agent_engine/runtime/agent_session_state.h"

namespace agent_engine {

// Forward declaration: AgentRuntimeDependencies lives in the composition/ layer
// (the only layer allowed to include all of services/). Holding it via
// shared_ptr + forward declaration keeps runtime/ headers from transitively
// pulling llm//tools//skills/ headers (layering inversion fixed in Task 4.1).
// The full definition is visible only in agent_runtime_context.cpp.
struct AgentRuntimeDependencies;

// One typed Agent runtime context per AgentWorkflow. Derives from the generic
// graphflow::core::NodeRuntimeContext so it can be carried opaquely through NodeConfig
// and checked-converted back at Agent node construction time. Owns the complete
// Agent-scoped runtime: immutable config, mutable session state, execution
// gate, and injected Claw dependencies. NOT a generic lookup container.
class AgentRuntimeContext final : public graphflow::core::NodeRuntimeContext {
public:
    AgentRuntimeContext(AgentConfig config);

    const AgentConfig& config() const noexcept { return m_config; }
    AgentSessionState& session() noexcept { return m_session; }
    const AgentSessionState& session() const noexcept { return m_session; }
    AgentExecutionGate& executionGate() noexcept { return m_executionGate; }
    const AgentExecutionGate& executionGate() const noexcept {
        return m_executionGate;
    }

    // ---- Claw runtime dependencies (Task 3) ------------------------------
    // The shared Claw handles (LLM/skills/permissions/tools/orchestrator/
    // subagents) the agent workflow run depends on. Populated by the
    // composition factory via setDependencies() before initialize().
    //
    // Held via shared_ptr<AgentRuntimeDependencies> + forward declaration so
    // this header does NOT pull the services/ (llm/tools/skills) includes.
    // The definitions live in agent_runtime_context.cpp (which sees the full
    // type). dependencies() dereferences the shared_ptr, so the held pointer
    // must be non-null — the constructor default-constructs an instance.
    AgentRuntimeDependencies& dependencies() noexcept;
    const AgentRuntimeDependencies& dependencies() const noexcept;
    // Set the Claw dependencies (composition factory wiring). Takes a
    // shared_ptr (the holder's natural storage form); the composition factory
    // wraps a value into make_shared<...>(...) at the call site. Mutating
    // this during a running turn is not advised.
    void setDependencies(std::shared_ptr<AgentRuntimeDependencies> d) noexcept;

private:
    AgentConfig m_config;
    AgentSessionState m_session;
    AgentExecutionGate m_executionGate;
    std::shared_ptr<AgentRuntimeDependencies> m_dependencies;
};

}  // namespace agent_engine
#endif  // AGENT_WORKFLOW_RUNTIME_AGENT_RUNTIME_CONTEXT_H
