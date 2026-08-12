"""Pure-Python GUI state controller (no Qt dependency).

The Qt view (``sdk/python/examples/agent_engine_gui.py``) calls into the
controller to push UI transitions (agent created, submit accepted, resume
accepted, agent destroyed) and to forward polled events. The controller
exposes observable state the view renders. This separation lets the state
machine be unit-tested without a display.

Differences from the upstream ``agent_workflow_sdk`` controller, driven by the
``graphflow_agent_engine`` event model:

* ``Event.type`` is a **str** holding an :class:`EventType` value (e.g.
  ``"completed"``), not an enum instance — we compare against
  ``EventType.COMPLETED.value``.
* A mid-turn question lives on ``ev.question`` (an :class:`EventQuestion` with
  ``.header`` / ``.question`` / ``.options``); there is no ``multi_select``
  flag, so the controller treats every question as single-select.
* Each option is an :class:`EventQuestionOption` (``label`` / ``value`` /
  ``description``). The fake provider emits an empty ``.value`` — callers fall
  back to ``.label`` when building the answer (mirrors the SDK's
  ``first_option_responder``).
* A permission event is presented as a dedicated allow/deny pending card while
  preserving the native event's distinct ``permission`` type.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from enum import Enum
from typing import List, Optional

from graphflow_agent_engine.types import (
    Event,
    EventQuestion,
    EventQuestionOption,
    EventType,
)


class UiState(Enum):
    IDLE = "idle"
    RUNNING = "running"
    WAITING_FOR_USER = "waiting_for_user"


@dataclass
class PendingQuestion:
    header: str = ""
    question: str = ""
    options: List[EventQuestionOption] = field(default_factory=list)
    kind: str = "question"


class GuiController:
    """Observable state machine driven by view transitions and engine events."""

    def __init__(self) -> None:
        self._state = UiState.IDLE
        self._agent_id = ""
        self._pending: Optional[PendingQuestion] = None
        self.last_response: str = ""
        self.last_error: str = ""

    # ---- Observable state ----
    @property
    def state(self) -> UiState:
        return self._state

    @property
    def agent_id(self) -> str:
        return self._agent_id

    @property
    def can_send(self) -> bool:
        return self._state == UiState.IDLE and bool(self._agent_id)

    @property
    def can_cancel(self) -> bool:
        return self._state in (UiState.RUNNING, UiState.WAITING_FOR_USER)

    @property
    def pending_question(self) -> Optional[PendingQuestion]:
        return self._pending

    # ---- Transitions driven by the view ----
    def on_agent_created(self, agent_id: str) -> None:
        self._agent_id = agent_id
        self._state = UiState.IDLE
        self._pending = None
        self.last_response = ""
        self.last_error = ""

    def on_agent_destroyed(self) -> None:
        self._agent_id = ""
        self._state = UiState.IDLE
        self._pending = None

    def on_submit_accepted(self) -> None:
        if self._state == UiState.IDLE:
            self._state = UiState.RUNNING
            self._pending = None
            self.last_error = ""

    def on_resume_accepted(self) -> None:
        if self._state == UiState.WAITING_FOR_USER:
            self._state = UiState.RUNNING
            self._pending = None

    def on_cancel_done(self) -> None:
        self._state = UiState.IDLE
        self._pending = None

    # ---- Event ingestion ----
    def handle_event(self, ev: Event) -> None:
        """Route a polled :class:`Event` to a state transition.

        ``progress`` / ``tool_start`` / ``tool_end`` / ``created`` /
        ``destroyed`` / ``cancel_requested`` carry no state change here — the
        view renders them directly from the event while the controller stays
        in ``RUNNING``.
        """
        # Only consider events for the agent we currently own.
        if ev.agent_id != self._agent_id:
            return

        t = ev.type

        if t == EventType.QUESTION.value:
            q: Optional[EventQuestion] = ev.question
            opts = list(q.options) if q is not None else []
            self._pending = PendingQuestion(
                header=q.header if q else "",
                question=q.question if q else "",
                options=opts,
            )
            self._state = UiState.WAITING_FOR_USER
            return

        if t == EventType.PERMISSION.value:
            permission = ev.permission
            tool = permission.tool_call if permission is not None else None
            tool_name = tool.name if tool is not None else "unknown"
            tool_input = tool.input if tool is not None else ""
            reason = permission.reason if permission is not None else ""
            details = reason or f"Allow tool '{tool_name}' to run?"
            if tool_input:
                details += f"\nTool: {tool_name}\nInput: {tool_input}"
            self._pending = PendingQuestion(
                header="Permission",
                question=details,
                options=[
                    EventQuestionOption(
                        label="Allow", value="allow",
                        description="Run this tool call",
                    ),
                    EventQuestionOption(
                        label="Deny", value="deny",
                        description="Do not run this tool call",
                    ),
                ],
                kind="permission",
            )
            self._state = UiState.WAITING_FOR_USER
            return

        if t == EventType.COMPLETED.value:
            self.last_response = ev.content or ""
            self.last_error = ""
            self._state = UiState.IDLE
            self._pending = None
            return

        if t == EventType.FAILED.value:
            self.last_error = ev.error_message or ev.error_code or "unknown error"
            self._state = UiState.IDLE
            self._pending = None
            return

        if t == EventType.CANCELLED.value:
            self._state = UiState.IDLE
            self._pending = None
            return

        if t == EventType.STARTED.value:
            # We normally enter RUNNING via on_submit_accepted; defend against
            # an out-of-order STARTED (e.g. resume path) by bumping IDLE→RUNNING.
            if self._state == UiState.IDLE:
                self._state = UiState.RUNNING
            return

        # progress / tool_start / tool_end / created / destroyed /
        # cancel_requested → no state change.
        return
