#ifndef AGENT_ENGINE_RUNTIME_ENGINE_SUBAGENT_EXECUTOR_H
#define AGENT_ENGINE_RUNTIME_ENGINE_SUBAGENT_EXECUTOR_H

#include <memory>

#include "agent_engine/tools/subagent_executor.h"  // agent_engine::ISubagentExecutor / ISubagentExecution / SubagentRequest / SubagentResult
#include "agent_engine/agent_config.h"  // AgentConfig
#include "agent_engine/agent_engine.h"  // AgentEngine::ControlBlock

namespace agent_engine {

// ============================================================================
// EngineSubagentExecutor
// ============================================================================
//
// A agent_engine::ISubagentExecutor backed by an AgentEngine.
// Each AgentTool (subagent_type) invocation creates a fresh child
// AgentWorkflow via the manager, submits the request.prompt, waits for the
// child's terminal AgentEvent (RequestCompleted / RequestFailed), converts
// it to a claw SubagentResult, then tears the child down exactly once.
//
// Lifetime / safety design
// -------------------------
//   - The manager owns a std::shared_ptr<ControlBlock> (created in its ctor).
//     The ControlBlock holds a raw back-pointer to the manager plus an atomic
//     `stopped` flag (flipped in manager::stop()).
//   - This executor holds a std::weak_ptr<ControlBlock>. start() locks it:
//       * expired  => the manager is destroyed -> return an execution whose
//         wait() yields {success=false, error="manager destroyed"} WITHOUT
//         touching the manager.
//       * alive but stopped => return {success=false, error="manager stopped"}.
//       * alive + not stopped => safe to dereference cb->manager, because the
//         ControlBlock is owned by the manager: if the ControlBlock is alive
//         the manager that owns it has NOT begun destruction. (The manager
//         destructor runs stop() which sets stopped=true and joins worker
//         threads BEFORE the shared_ptr<ControlBlock> is destroyed, so a
//         concurrent lock sees stopped=true and short-circuits.)
//
// Depth enforcement
// ------------------
//   The authoritative depth is carried in the SubagentRequest (filled by the
//   parent runtime's turn.depth+1 — never trusted from model-supplied JSON).
//   start() rejects depth >= m_maxDepth without creating a child, returning
//   {success=false, error="max agent depth exceeded"}.
//
// Concurrency / deadlock-freedom
// -------------------------------
//   The parent AgentTool::execute() runs on the PARENT workflow's serial
//   worker. wait() blocks that worker on a condition variable. The CHILD
//   workflow has its OWN SerialExecutor + worker thread, so the child's turn
//   progresses independently and its terminal event is published on the
//   child's worker. The manager forwards that event to this executor's
//   handler, which sets the result + notifies the cv, unblocking the parent's
//   wait(). No shared worker thread => no deadlock.
//
// What this task does NOT do
// ---------------------------
//   The executor is constructed per-agent in AgentEngine::createAgent
//   and stored on the agent's AgentRuntimeDependencies::subagents. The AgentTool
//   in the agent's ToolManager only RECEIVES the executor once Task 12 calls
//   registerDefaultTools(toolManager, skills, executor). Until then, the
//   executor is set on dependencies().subagents but AgentTool sees null. This
//   task provides the mechanism; the production factory wiring is Task 12.
class EngineSubagentExecutor : public agent_engine::ISubagentExecutor {
public:
    // control: weak ref to the manager's ControlBlock (lifetime guard).
    // childConfigTemplate: the AgentConfig cloned for each child;
    //   per-request `model` overrides the template's llm.model when non-empty.
    // maxDepth: the max sub-agent nesting depth; depth >= maxDepth is rejected.
    EngineSubagentExecutor(std::shared_ptr<AgentEngine::ControlBlock> control,
                            AgentId parentAgentId,
                            AgentConfig childConfigTemplate,
                            int maxDepth);

    // agent_engine::ISubagentExecutor
    std::shared_ptr<agent_engine::ISubagentExecution> start(
        const agent_engine::SubagentRequest& request) override;

    static AgentId createChild(
        const std::shared_ptr<AgentEngine::ControlBlock>& control,
        const AgentConfig& config,
        const AgentId& parentAgentId);
    static DestroyResult destroyChild(
        const std::shared_ptr<AgentEngine::ControlBlock>& control,
        const AgentId& childAgentId);

private:
    std::weak_ptr<AgentEngine::ControlBlock> m_control;
    AgentId m_parentAgentId;
    AgentConfig m_childConfigTemplate;
    int m_maxDepth;
};

}  // namespace agent_engine
#endif  // AGENT_ENGINE_RUNTIME_ENGINE_SUBAGENT_EXECUTOR_H
