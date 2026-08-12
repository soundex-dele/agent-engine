"""Register a Python function as a native agent_engine tool.

Set OPENAI_API_KEY, then run from the repository root:

    python sdk/python/examples/custom_tool_workflow.py
"""

from __future__ import annotations

import os
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[3]
SDK_ROOT = REPO_ROOT / "sdk" / "python"
if str(SDK_ROOT) not in sys.path:
    sys.path.insert(0, str(SDK_ROOT))

from graphflow_agent_engine import (  # noqa: E402
    Engine,
    EngineConfig,
    PermissionDecision,
    ToolDefinition,
    ToolPermissionLevel,
)


def add_numbers(arguments, context):
    """Runs on the agent's native worker thread with the Python GIL held."""
    del context
    return {"sum": arguments["a"] + arguments["b"]}


definition = ToolDefinition(
    name="python_add",
    description="Add two integers and return their sum.",
    input_schema={
        "type": "object",
        "properties": {
            "a": {"type": "integer"},
            "b": {"type": "integer"},
        },
        "required": ["a", "b"],
        "additionalProperties": False,
    },
    permission=ToolPermissionLevel.SAFE,
    concurrency_safe=True,
    read_only=True,
)

config = EngineConfig(
    workflow_config_file=str(
        REPO_ROOT / "examples" / "agent_workflow.json"
    ),
    default_provider="openai",
    llm_model="gpt-4.1",
    enable_permissions=True,
)

with Engine(
    config,
    api_key=os.environ.get("OPENAI_API_KEY", ""),
    tools=[(definition, add_numbers)],
) as engine:
    engine.on_permission(lambda _name, _input: PermissionDecision.allow())
    result = engine.query("Use python_add to calculate 17 + 25.")
    print(result.final_answer)
