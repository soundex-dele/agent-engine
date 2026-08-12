from types import SimpleNamespace

import pytest

from graphflow_agent_engine import (
    AgentEngineError,
    Engine,
    Manager,
    ToolContext,
    ToolDefinition,
    ToolExecutionResult,
    ToolPermissionLevel,
)


class _Accepted:
    name = "accepted"


class _FakeApi:
    def __init__(self):
        self.definition = None
        self.callback = None

    def register_tool(self, definition, callback):
        self.definition = definition
        self.callback = callback
        return SimpleNamespace(status=_Accepted(), error_message="")


def _manager_with_fake_api():
    manager = Manager.__new__(Manager)
    manager._stopped = False
    manager._lock = None
    manager._api = _FakeApi()
    from graphflow_agent_engine._native_loader import load_native

    manager._native_module = load_native()
    return manager


def _definition():
    return ToolDefinition(
        name="python_add",
        description="Add two integers",
        input_schema={
            "type": "object",
            "properties": {
                "a": {"type": "integer"},
                "b": {"type": "integer"},
            },
            "required": ["a", "b"],
        },
        permission=ToolPermissionLevel.SAFE,
        read_only=True,
    )


def test_manager_callback_converts_json_arguments_context_and_result():
    manager = _manager_with_fake_api()
    seen = []

    manager.register_tool(
        _definition(),
        lambda args, context: (
            seen.append((args, context)) or {"sum": args["a"] + args["b"]}
        ),
    )
    result = manager._api.callback(
        '{"a":2,"b":3}',
        SimpleNamespace(request_id=42, cancellation_requested=False),
    )

    assert manager._api.definition.name == "python_add"
    assert result.success is True
    assert result.result_json == '{"sum": 5}'
    assert seen[0][0] == {"a": 2, "b": 3}
    assert isinstance(seen[0][1], ToolContext)
    assert seen[0][1].request_id == 42


def test_explicit_failure_result_is_preserved():
    manager = _manager_with_fake_api()
    manager.register_tool(
        _definition(),
        lambda _args, _context: ToolExecutionResult(
            success=False, error_message="nope"
        ),
    )

    result = manager._api.callback(
        "{}", SimpleNamespace(request_id=1, cancellation_requested=False)
    )

    assert result.success is False
    assert result.error_message == "nope"


def test_native_registration_closes_after_first_agent(fake_config):
    with Manager() as manager:
        manager.register_tool(_definition(), lambda args, _context: args)
        manager.create_agent(fake_config)

        with pytest.raises(AgentEngineError, match="before the first agent"):
            manager.register_tool(
                ToolDefinition(
                    name="too_late",
                    description="Late tool",
                    input_schema={"type": "object"},
                ),
                lambda args, _context: args,
            )


def test_engine_registers_constructor_tools_before_agent_creation(fake_config):
    calls = []
    tools = [
        (
            _definition(),
            lambda args, context: calls.append((args, context)) or args,
        )
    ]

    with Engine(fake_config, tools=tools) as engine:
        # The stock fake provider does not select python_add, but successful
        # construction proves registration happened before create_agent.
        assert engine._agent_id
