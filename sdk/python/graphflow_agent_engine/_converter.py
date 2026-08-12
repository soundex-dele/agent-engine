"""Native <-> public type conversion for ``graphflow_agent_engine``.

Pure functions; the native module is imported lazily (via :func:`_native`) so
this module remains importable before the ``.pyd`` exists — the pure-Python
types layer is unit-testable without it. Mirrors the
``agent_workflow_sdk/_converter.py`` layout.

Enum mapping strategy: the native pybind11 enums expose snake_case ``.name``
attributes (e.g. ``ApiEventType.completed.name == "completed"``) that match
the string values of the Python :class:`~graphflow_agent_engine.types.EventType`
/ :class:`~graphflow_agent_engine.types.ProgressCategory` / etc. mirrors 1:1,
so we stringify via ``.name``. We never hardcode native int values — those are
C++-side implementation details and could shift.
"""

from __future__ import annotations

import json
from typing import Any, Optional, Tuple

from .types import (
    ErrorCode,
    Event,
    EventQuestion,
    EventQuestionOption,
    EventPermission,
    EventToolCall,
    EventUsage,
    EventType,
    ProgressCategory,
    QuestionAnswer,
    ToolCallStatus,
    ToolDefinition,
)

# ----------------------------------------------------------------------------
# Lazy native import — no hard import-time dependency on the .pyd.
# ----------------------------------------------------------------------------

_NATIVE = None


def _native():
    """Return the cached native module, loading it on first use."""
    global _NATIVE
    if _NATIVE is None:
        from ._native_loader import load_native
        _NATIVE = load_native()
    return _NATIVE


def _enum_name(native_enum: Any, default: str) -> str:
    """Stringify a native enum member via its ``.name``.

    Pybind11 enum members expose ``.name`` as the snake_case value string
    registered in the binding (see ``agent_engine_bindings.cpp``), which matches
    the Python mirror enum string values exactly. Falls back to ``default`` for
    forward-compatible safety.
    """
    try:
        return native_enum.name
    except AttributeError:  # pragma: no cover - defensive
        return default


# ----------------------------------------------------------------------------
# Credentials / request / answer → native
# ----------------------------------------------------------------------------


def credentials_to_native(api_key: str = "", base_url: str = "", model: str = ""):
    """Build a native ``Credentials`` struct from individual fields."""
    n = _native()
    c = n.Credentials()
    c.api_key = api_key or ""
    c.base_url = base_url or ""
    c.model = model or ""
    return c


def request_to_native(
    text: str,
    system_prompt: str = "",
    preload_skills: Optional[list[str]] = None,
):
    """Build a native ``ApiUserRequest`` from a prompt string."""
    n = _native()
    req = n.ApiUserRequest()
    req.text = text or ""
    req.system_prompt = system_prompt or ""
    req.preload_skills = list(preload_skills or [])
    return req


def answer_to_native(answer=None, selections=None):
    """Build a native ``ApiUserAnswer``.

    Accepts either a :class:`~graphflow_agent_engine.types.QuestionAnswer`
    (its ``custom_text`` / ``selections`` are used) or a plain text string,
    with an optional ``selections`` override. Mirrors the flexibility of the
    C++ smoke's ``answerFor`` (text + selectedValues both populated).
    """
    n = _native()
    na = n.ApiUserAnswer()

    text = ""
    sels: list = []
    if isinstance(answer, QuestionAnswer):
        text = answer.custom_text or ""
        sels = list(answer.selections) if answer.selections else []
    elif isinstance(answer, str):
        text = answer
    elif answer is None:
        text = ""
    else:
        text = str(answer)

    if selections is not None:
        sels = list(selections)

    na.text = text
    na.selected_values = sels
    return na


def tool_definition_to_native(definition: ToolDefinition):
    """Build a native ``ApiToolDefinition`` from the public dataclass."""
    n = _native()
    native_definition = n.ApiToolDefinition()
    native_definition.name = definition.name
    native_definition.description = definition.description
    native_definition.input_schema = json.dumps(
        definition.input_schema, ensure_ascii=False
    )
    native_definition.permission = getattr(
        n.ApiPermissionLevel, definition.permission.value
    )
    native_definition.concurrency_safe = definition.concurrency_safe
    native_definition.read_only = definition.read_only
    return native_definition


# ----------------------------------------------------------------------------
# Native event → Python Event
# ----------------------------------------------------------------------------


def _question_from_native(nq) -> Optional[EventQuestion]:
    if nq is None:
        return None
    try:
        opts = [
            EventQuestionOption(
                label=getattr(o, "label", ""),
                value=getattr(o, "value", ""),
                description=getattr(o, "description", ""),
            )
            for o in nq.options
        ]
    except AttributeError:
        opts = []
    return EventQuestion(
        header=getattr(nq, "header", ""),
        question=getattr(nq, "question", ""),
        options=opts,
    )


def _tool_call_from_native(ntc) -> Optional[EventToolCall]:
    if ntc is None:
        return None
    return EventToolCall(
        id=getattr(ntc, "id", ""),
        name=getattr(ntc, "name", ""),
        input=getattr(ntc, "input", ""),
        result=getattr(ntc, "result", ""),
        status=_enum_name(getattr(ntc, "status", None), ToolCallStatus.SUCCEEDED.value),
        error_message=getattr(ntc, "error_message", ""),
    )


def _permission_from_native(np) -> Optional[EventPermission]:
    if np is None:
        return None
    return EventPermission(
        tool_call=_tool_call_from_native(getattr(np, "tool_call", None))
        or EventToolCall(),
        level=_enum_name(getattr(np, "level", None), "safe"),
        reason=getattr(np, "reason", ""),
    )


def _usage_from_native(nu) -> Optional[EventUsage]:
    if nu is None:
        return None
    return EventUsage(
        prompt_tokens=int(getattr(nu, "prompt_tokens", 0)),
        completion_tokens=int(getattr(nu, "completion_tokens", 0)),
        total_tokens=int(getattr(nu, "total_tokens", 0)),
    )


def event_from_native(ne) -> Event:
    """Map a native ``ApiEvent`` to a Python :class:`Event`.

    Only the subset of fields relevant to ``type`` is populated for a given
    event; nested ``question`` / ``tool_call`` / ``usage`` are filled when
    present (non-default) on the native side.
    """
    ev = Event()
    ev.agent_id = getattr(ne, "agent_id", "")
    ev.type = _enum_name(getattr(ne, "type", None), EventType.PROGRESS.value)
    ev.content = getattr(ne, "content", "")
    ev.progress_category = _enum_name(
        getattr(ne, "progress_category", None), ProgressCategory.CONTENT.value
    )
    ev.tool_call_id = getattr(ne, "tool_call_id", "")
    ev.query_id = getattr(ne, "query_id", "")
    ev.request_id = int(getattr(ne, "request_id", 0))
    ev.error_code = _enum_name(getattr(ne, "error_code", None), ErrorCode.NONE.value)
    ev.error_message = getattr(ne, "error_message", "")

    ev.question = _question_from_native(getattr(ne, "question", None))
    ev.permission = _permission_from_native(getattr(ne, "permission", None))
    ev.tool_call = _tool_call_from_native(getattr(ne, "tool_call", None))
    ev.usage = _usage_from_native(getattr(ne, "usage", None))
    return ev


# ----------------------------------------------------------------------------
# Native result structs → Python status strings
# ----------------------------------------------------------------------------


def create_result_from_native(nr) -> Tuple[str, str, str]:
    """Return ``(status_str, agent_id, error_message)`` from ``ApiCreateResult``.

    The status string is the :class:`~graphflow_agent_engine.types.CreateStatus`
    value (e.g. ``"accepted"`` / ``"missing_api_key"``); the caller maps it to
    typed exceptions.
    """
    return (
        _enum_name(getattr(nr, "status", None), "internal_error"),
        getattr(nr, "agent_id", ""),
        getattr(nr, "error_message", ""),
    )


def op_status_from_native(nr) -> str:
    """Return the status string from a native ``*Result`` with a ``.status`` field.

    Used for submit / resume / cancel / destroy results — their status enum
    ``.name`` matches the corresponding Python status enum string value.
    """
    return _enum_name(getattr(nr, "status", None), "stopped")
