from graphflow_agent_engine.engine import Engine
from graphflow_agent_engine.types import (
    Event,
    EventPermission,
    EventToolCall,
    PermissionDecision,
)


class _Manager:
    def __init__(self) -> None:
        self.resumes = []

    def resume(self, agent_id, *, text="", selections=None):
        self.resumes.append((agent_id, text, selections))


def _engine(callback=None):
    engine = Engine.__new__(Engine)
    engine._manager = _Manager()
    engine._agent_id = "agent-1"
    engine._permission_callback = callback
    return engine


def _event():
    return Event(
        permission=EventPermission(
            tool_call=EventToolCall(name="Bash", input='{"command":"dir"}'),
            level="execution",
            reason="Allow Bash?",
        )
    )


def test_permission_callback_allow_resumes_with_explicit_allow():
    seen = []
    engine = _engine(
        lambda name, input_json: (
            seen.append((name, input_json)) or PermissionDecision.allow()
        )
    )

    engine._handle_permission(_event())

    assert seen == [("Bash", '{"command":"dir"}')]
    assert engine._manager.resumes == [("agent-1", "allow", ["allow"])]


def test_missing_permission_callback_denies_by_default():
    engine = _engine()

    engine._handle_permission(_event())

    assert engine._manager.resumes == [("agent-1", "deny", ["deny"])]
