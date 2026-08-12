"""Unit tests for the Qt-free :class:`GuiController`.

Pure Python — no Qt, no display, no native module required. Drives fake
:class:`Event` objects through ``handle_event`` and asserts the
IDLE → RUNNING → WAITING_FOR_USER → RUNNING → IDLE transition chain plus the
terminal/error paths.

Adapted from ``agent_workflow_sdk_gui/tests/test_controller.py``; the
``multi_select`` case is dropped (our ``Event`` model has no ``multi_select``
flag) and replaced with coverage of the fake provider's empty-option-value
shape and event filtering by ``agent_id``.
"""

from __future__ import annotations

from graphflow_agent_engine.types import (
    ErrorCode,
    Event,
    EventQuestion,
    EventQuestionOption,
    EventPermission,
    EventToolCall,
    EventType,
)
from graphflow_agent_engine_gui.controller import GuiController, UiState


def _completed_event() -> Event:
    return Event(type=EventType.COMPLETED.value, agent_id="a1", content="done")


def _question_event() -> Event:
    return Event(
        type=EventType.QUESTION.value,
        agent_id="a1",
        question=EventQuestion(
            header="Pick",
            question="Which?",
            options=[
                EventQuestionOption(label="A", value="a"),
                EventQuestionOption(label="B", value="b"),
            ],
        ),
    )


def _failed_event() -> Event:
    return Event(
        type=EventType.FAILED.value,
        agent_id="a1",
        error_code=ErrorCode.INTERNAL.value,
        error_message="boom",
    )


def _permission_event() -> Event:
    return Event(
        type=EventType.PERMISSION.value,
        agent_id="a1",
        permission=EventPermission(
            tool_call=EventToolCall(name="Bash", input='{"command":"dir"}'),
            level="execution",
            reason="Allow tool 'Bash' to run?",
        ),
    )


def test_initial_state_no_agent():
    c = GuiController()
    assert c.state == UiState.IDLE
    assert c.agent_id == ""
    assert c.can_send is False
    assert c.can_cancel is False


def test_create_agent_enables_send():
    c = GuiController()
    c.on_agent_created("a1")
    assert c.state == UiState.IDLE
    assert c.agent_id == "a1"
    assert c.can_send is True


def test_submit_transitions_to_running_and_disables_send():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    assert c.state == UiState.RUNNING
    assert c.can_send is False
    assert c.can_cancel is True


def test_completed_event_restores_idle():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    c.handle_event(_completed_event())
    assert c.state == UiState.IDLE
    assert c.can_send is True
    assert c.last_response == "done"


def test_question_event_transitions_to_waiting():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    c.handle_event(_question_event())
    assert c.state == UiState.WAITING_FOR_USER
    pq = c.pending_question
    assert pq is not None
    assert pq.header == "Pick"
    assert pq.question == "Which?"
    assert len(pq.options) == 2
    assert pq.options[0].label == "A"
    assert pq.options[0].value == "a"


def test_permission_event_exposes_allow_deny_and_waits_for_user():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()

    c.handle_event(_permission_event())

    assert c.state == UiState.WAITING_FOR_USER
    pending = c.pending_question
    assert pending is not None
    assert pending.kind == "permission"
    assert "Bash" in pending.question
    assert [option.value for option in pending.options] == ["allow", "deny"]


def test_resume_restores_running_then_completed_to_idle():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    c.handle_event(_question_event())
    c.on_resume_accepted()
    assert c.state == UiState.RUNNING
    c.handle_event(_completed_event())
    assert c.state == UiState.IDLE
    assert c.last_response == "done"


def test_failed_event_restores_idle_with_error():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    c.handle_event(_failed_event())
    assert c.state == UiState.IDLE
    assert c.last_error == "boom"


def test_failed_event_without_message_falls_back_to_error_code():
    ev = Event(type=EventType.FAILED.value, agent_id="a1",
               error_code=ErrorCode.CONFIGURATION.value, error_message="")
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    c.handle_event(ev)
    assert c.state == UiState.IDLE
    assert c.last_error == ErrorCode.CONFIGURATION.value


def test_destroy_agent_clears_state():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_agent_destroyed()
    assert c.agent_id == ""
    assert c.can_send is False
    assert c.state == UiState.IDLE


def test_cancel_done_restores_idle():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    c.handle_event(_question_event())
    assert c.state == UiState.WAITING_FOR_USER
    c.on_cancel_done()
    assert c.state == UiState.IDLE
    assert c.can_send is True


def test_events_for_other_agents_are_ignored():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    ev = Event(type=EventType.COMPLETED.value, agent_id="OTHER", content="x")
    c.handle_event(ev)
    assert c.state == UiState.RUNNING  # unchanged
    assert c.last_response == ""


def test_progress_tool_created_events_do_not_change_state():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    for t in (
        EventType.PROGRESS.value,
        EventType.TOOL_START.value,
        EventType.TOOL_END.value,
        EventType.CREATED.value,
        EventType.DESTROYED.value,
    ):
        c.handle_event(Event(type=t, agent_id="a1", content="x"))
        assert c.state == UiState.RUNNING


def test_cancelled_event_restores_idle():
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    c.handle_event(Event(type=EventType.CANCELLED.value, agent_id="a1"))
    assert c.state == UiState.IDLE
    assert c.can_send is True


def test_question_event_with_empty_option_value_is_supported():
    """The fake provider emits options with empty ``.value``; the controller
    keeps the option objects intact so the view can fall back to ``.label``
    when building the resume selections (mirrors first_option_responder)."""
    ev = Event(
        type=EventType.QUESTION.value,
        agent_id="a1",
        question=EventQuestion(
            header="Approach",
            question="Which approach would you like to take?",
            options=[
                EventQuestionOption(label="Option A", value="",
                                    description="Continue with the default"),
                EventQuestionOption(label="Option B", value="",
                                    description="Use an alternative method"),
            ],
        ),
    )
    c = GuiController()
    c.on_agent_created("a1")
    c.on_submit_accepted()
    c.handle_event(ev)
    assert c.state == UiState.WAITING_FOR_USER
    pq = c.pending_question
    assert pq is not None
    assert pq.options[0].value == ""
    assert pq.options[0].label == "Option A"
    # Answer built by the view would fall back to the label:
    assert (pq.options[0].value or pq.options[0].label) == "Option A"
