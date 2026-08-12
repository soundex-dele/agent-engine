# Agent Engine

A merged C++17 agent engine for GraphFlow: the claw LLM/tools/skills/permissions
runtime and the graph-based agent-workflow runtime, unified under a single
`namespace agent_engine` and a single static library `agent_engine`.

## What's in here

Two layers, one namespace:

- **`include/agent_engine/{core,llm,skills,tools,commands,bridge}` + `src/...`**
  — the former `claw_agent_engine`: LLM providers (Anthropic, OpenAI-adapter,
  fake), the tool system (manager, orchestrator, permission manager, the
  built-in tools), skills, the command registry, and the FFI bridge.
- **`include/agent_engine/{runtime,nodes,protocol}` + `agent_workflow*.h/.cpp`
  + `src/...`** — the former `agent_workflow`: the session-scoped, single-agent
  graph runtime. It drives an LLM through a ReAct-style loop using the model's
  native tool-calling, with a first-class `ask_user` pause/resume, and a
  maintenance chain (skill discovery, history trim, auto-compact,
  function-result clearing, system-prompt assembly) that runs before every
  completion.

The workflow graph is **not** hard-coded in C++; it is described by
[`examples/agent_workflow.json`](examples/agent_workflow.json) and assembled
at runtime by `graphflow::engine::GraphEngine` (which owns the EventBus,
Blackboard, JsonGraphBuilder, and instance-level NodeFactory).

## Type unification

After the merge there is **one** set of domain types — the claw shapes in
`agent_engine/core/types.h`:

- `agent_engine::Message` (one tool call per message; an OpenAI assistant
  message requesting N tool calls is represented as N claw Messages).
- `agent_engine::ToolCall` (`tool_name`, `tool_input` JSON string,
  `tool_call_id`).
- `agent_engine::ToolDefinition` (`name`, `description`, `input_schema`).
- `agent_engine::TokenUsage` (`prompt_tokens`, `completion_tokens`,
  `total_tokens`).

There is **no adapter layer**: the workflow protocol (OpenAI codec/transport)
and the nodes consume these types directly. `session().messages` is
`std::vector<agent_engine::Message>` end to end.

## FlowToken + condition routing

All routed edges carry a single `FlowToken` event; branch intent is expressed
by the edge `condition` label (`final` / `error` / `snapshot` / `progress`),
not by separate edge data types. The turn-scoped data slots (prompt /
completion / toolCalls / finalContent / terminalError) ride the FlowToken event
itself as a `shared_ptr<FlowPayload>` payload field, not a shared turn context.

13 active nodes are registered (`node_creators.cpp`); the 8 legacy single-stage
nodes (chat_completion / human_interaction / message_assembly / tool_execution /
tool_permission / tool_orchestration / tool_result / user_answer) and their
batch events have been removed.

## Building

```bash
cmake -S . -B build -G "Visual Studio 17 2022"
cmake --build build --config Debug --target agent_engine
```

`agent_engine` links `graphflow_engine`, `CURL::libcurl`, `Threads::Threads`,
`nlohmann_json`, and `utoolkit_logging`.

## Running the CLI

```bash
# Offline, no API key (fake provider):
./build/examples/agent_workflow/Debug/graphflow_agent_workflow_cli.exe \
    engine/agent_engine/examples/agent_workflow_config.fake.json

# Production (real OpenAI):
$env:OPENAI_API_KEY='<key>'
./build/examples/agent_workflow/Debug/graphflow_agent_workflow_cli.exe \
    engine/agent_engine/examples/agent_workflow_config.json
```

In the loop: type a message + Enter to submit a turn; when the agent asks a
question (`ask_user`), pick an option by number; type `exit` (or EOF) to quit.

## Layout

```
engine/agent_engine/
  include/agent_engine/        # public headers (core/llm/skills/tools/commands/
                              # bridge/nodes/runtime/protocol + agent_workflow*.h)
  src/                         # .cpp mirrors (plus bundled_skills/)
  examples/                    # agent_workflow.json + *_config*.json
  CMakeLists.txt
  README.md
```
# agent-engine

基于 GraphFlow 的 Agent Engine。`vendor/graphflow-cpp` 是固定版本的 Git submodule。

```powershell
git clone --recurse-submodules https://github.com/soundex-dele/agent-engine.git
cmake -S . -B build -DAGENT_ENGINE_BUILD_EXAMPLES=OFF
cmake --build build --config Debug
```

Windows 上建议通过 vcpkg 提供 CURL：

```powershell
cmake -S . -B build -DAGENT_ENGINE_BUILD_EXAMPLES=OFF `
  -DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake
```
