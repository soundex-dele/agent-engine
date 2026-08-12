# composition/

The **composition** layer is the assembly root of agent_engine: the ONLY layer
permitted to `#include` all of the `services/` layer (`llm/`, `tools/`,
`skills/`).

## Responsibility

Composition owns the concrete wiring that turns shared service instances into
an injectable dependency bag for the runtime. It does NOT contain runtime
logic, graph nodes, or protocol detail — it constructs objects and hands them
off.

## Contents

- `agent_runtime_dependencies.h/.cpp` — `AgentRuntimeDependencies`, a struct of
  `shared_ptr` handles (llm/skills/permissions/tools/orchestrator/subagents/
  transcripts) + parent-runtime metadata. This is the migration target for the
  per-agent runtime: shared LLM/skills handles are process-wide; per-agent
  permission/tools/orchestrator handles are agent-scoped.
- `default_tool_wiring.h/.cpp` — `registerDefaultTools(ToolManager&,
  SkillsManager, ISubagentExecutor)`: registers the canonical built-in tool set
  (Read/Write/Bash/Edit/Glob/Grep/TodoWrite/AskUserQuestion/Skill/Agent) into a
  `ToolManager`. Single source of truth for the built-in tool set.
- `ProductionAgentFactory` (declared in `agent_engine.h`, defined
  in `agent_workflow_manager.cpp`) — the production composition root: builds the
  full Claw runtime (LLMManager + provider, SkillsManager, PermissionManager,
  ToolManager + registerDefaultTools, ToolOrchestrator, optional
  TranscriptStore), packages them into an `AgentRuntimeDependencies`, and calls
  `workflow->bindDependencies(...)` before `initialize()`.

## Dependency direction

```
core → protocol → services (llm/tools/skills)
                  → runtime → composition → nodes → workflow → examples
```

- `composition` depends on `core`, `protocol`, `services`, `runtime`.
- `runtime/` does NOT include composition or services headers (it holds
  `AgentRuntimeDependencies` via a forward-declared `shared_ptr`, so the
  runtime headers stay free of service-layer includes — this is the layering
  invariant the composition layer exists to enforce).
- `nodes/` headers must not include services or composition; nodes reach
  services only through `AgentRuntimeContext::dependencies()`.
