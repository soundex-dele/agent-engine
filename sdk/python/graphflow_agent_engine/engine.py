"""Sync-surface ``Engine`` — single-agent blocking chat API.

Wraps a :class:`~graphflow_agent_engine.manager.Manager` (async, queue-based)
and aggregates the event stream into a blocking :meth:`query` returning a
:class:`~graphflow_agent_engine.types.QueryResult`. Mirrors the
``claw_agent_engine`` chat_demo shape: ``on_message`` / ``on_question`` /
``on_permission`` callbacks, a locally-accumulated message log, and
context-manager lifecycle.

Threading: events are produced on the native engine worker thread into the
Manager's queue; :meth:`query` consumes them on the calling thread.
:meth:`Manager.resume` is invoked from the calling thread while the worker is
idle waiting for the user's answer — no deadlock (the worker holds nothing the
caller needs, and the binding releases the GIL around the native call).
"""

from __future__ import annotations

import time
from typing import Any, Callable, List, Optional, Sequence, Tuple

from .exceptions import AgentEngineError, EngineStoppedError
from .manager import Manager
from .types import (
    EngineConfig,
    Event,
    EventType,
    PermissionBehavior,
    PermissionDecision,
    ProgressCategory,
    QueryResult,
    QueryStatus,
    QuestionAnswer,
    SDKMessage,
    SubmitStatus,
    TokenUsage,
    ToolCallStatus,
    ToolDefinition,
)


class Engine:
    """High-level single-agent blocking wrapper around :class:`Manager`.

    Usage::

        tools = [(definition, callback)]
        with Engine(config, api_key="...", tools=tools) as engine:
            engine.on_message(lambda msg: print(msg))
            result = engine.query("Hello")
            print(result.final_answer)
    """

    def __init__(
        self,
        config: EngineConfig,
        *,
        api_key: str = "",
        base_url: str = "",
        model: str = "",
        tools: Optional[Sequence[Tuple[ToolDefinition, Callable[..., Any]]]] = None,
    ) -> None:
        self._config = config
        self._api_key = api_key
        self._base_url = base_url
        self._model = model

        self._message_callback: Optional[Callable[[SDKMessage], None]] = None
        self._question_callback: Optional[
            Callable[[Any, Callable[[Any], None]], None]
        ] = None
        self._permission_callback: Optional[Callable[[str, str], Any]] = None

        self._messages: List[SDKMessage] = []
        self._closed = False
        self._manager: Optional[Manager] = Manager()
        for definition, callback in tools or ():
            self._manager.register_tool(definition, callback)
        # create_agent surfaces fatal failures as typed exceptions; let them
        # propagate out of __init__ (per the design spec's error handling).
        self._agent_id = self._manager.create_agent(
            config, api_key=api_key, base_url=base_url, model=model
        )

    # =========================================================================
    # Callback registration
    # =========================================================================

    def on_message(self, callback: Callable[[SDKMessage], None]) -> None:
        """Register a streaming callback for progress / tool / result events."""
        self._ensure_alive()
        self._message_callback = callback

    def on_question(
        self, callback: Callable[[Any, Callable[[Any], None]], None]
    ) -> None:
        """Register a callback for mid-turn questions.

        Invoked as ``callback(question, respond)`` where ``question`` is an
        :class:`~graphflow_agent_engine.types.EventQuestion` and
        ``respond(answer)`` resumes the turn. ``answer`` may be a
        :class:`~graphflow_agent_engine.types.QuestionAnswer` or a plain string.
        """
        self._ensure_alive()
        self._question_callback = callback

    def on_permission(self, callback: Callable[[str, str], Any]) -> None:
        """Register ``callback(tool_name, tool_input)`` for permission pauses.

        Return ``PermissionDecision``, a bool, or ``"allow"``/``"deny"``.
        With no callback, permission requests are denied by default.
        """
        self._ensure_alive()
        self._permission_callback = callback

    # =========================================================================
    # Core query loop
    # =========================================================================

    def query(
        self,
        text: str,
        *,
        system_prompt: str = "",
        preload_skills: Optional[List[str]] = None,
    ) -> QueryResult:
        """Submit ``text`` and block until a terminal event arrives.

        Per the design spec, terminal FAILED / CANCELLED states are reported via
        :class:`QueryResult` (not raised). Only transport / unexpected errors
        (e.g. submit rejected as Busy) raise :class:`AgentEngineError`.
        """
        self._ensure_alive()
        assert self._manager is not None  # narrowed by _ensure_alive
        start = time.monotonic()

        # Record the user turn at the head of this query's observed messages.
        self._messages.append(SDKMessage(type="user", content=text))

        submit_status = self._manager.submit(
            self._agent_id,
            text,
            system_prompt=system_prompt,
            preload_skills=preload_skills,
        )
        if submit_status != SubmitStatus.ACCEPTED:
            raise AgentEngineError(
                f"submit rejected: {submit_status.value} "
                f"({self._submit_detail(submit_status)})"
            )

        final_answer = ""
        error_message = ""
        tokens = TokenUsage()
        result_status = QueryStatus.COMPLETED
        query_id = ""

        while True:
            ev = self._manager.wait_for_event()
            if ev is None:
                # Should not happen with an indefinite block, but guard anyway.
                continue
            if ev.request_id:
                query_id = str(ev.request_id)

            # --- streaming / tool events ---
            if ev.type == EventType.PROGRESS.value:
                self._handle_progress(ev)
            elif ev.type == EventType.TOOL_START.value:
                self._handle_tool_start(ev)
            elif ev.type == EventType.TOOL_END.value:
                self._handle_tool_end(ev)
            # --- mid-turn question ---
            elif ev.type == EventType.QUESTION.value:
                self._handle_question(ev)
            elif ev.type == EventType.PERMISSION.value:
                self._handle_permission(ev)
            # --- terminal ---
            elif ev.type == EventType.COMPLETED.value:
                final_answer = ev.content or ""
                if ev.usage is not None:
                    tokens = TokenUsage(
                        prompt_tokens=ev.usage.prompt_tokens,
                        completion_tokens=ev.usage.completion_tokens,
                        total_tokens=ev.usage.total_tokens,
                    )
                self._messages.append(SDKMessage(type="result", content=final_answer))
                result_status = QueryStatus.COMPLETED
                break
            elif ev.type == EventType.FAILED.value:
                error_message = ev.error_message or "Query failed"
                result_status = QueryStatus.FAILED
                break
            elif ev.type == EventType.CANCELLED.value:
                error_message = ev.error_message or "Query cancelled"
                result_status = QueryStatus.CANCELLED
                break
            # created / started / destroyed / cancel_requested: ignored.

        duration_ms = int((time.monotonic() - start) * 1000)
        return QueryResult(
            status=result_status,
            final_answer=final_answer,
            error_message=error_message,
            token_usage=tokens,
            duration_ms=duration_ms,
            query_id=query_id,
        )

    # --- per-type dispatch helpers ------------------------------------------

    def _handle_progress(self, ev: Event) -> None:
        subtype = ev.progress_category or ProgressCategory.CONTENT.value
        msg = SDKMessage(type="progress", subtype=subtype, content=ev.content)
        self._messages.append(msg)
        self._emit(msg)

    def _handle_tool_start(self, ev: Event) -> None:
        tc = ev.tool_call
        msg = SDKMessage(
            type="tool_use",
            tool_name=tc.name if tc else "",
            content=tc.input if tc else "",
            tool_use_id=tc.id if tc else "",
        )
        self._messages.append(msg)
        self._emit(msg)

    def _handle_tool_end(self, ev: Event) -> None:
        tc = ev.tool_call
        is_error = bool(tc and tc.status == ToolCallStatus.FAILED.value)
        msg = SDKMessage(
            type="tool_result",
            content=tc.result if tc else "",
            is_error=is_error,
            error_message=tc.error_message if tc else "",
        )
        self._messages.append(msg)
        self._emit(msg)

    def _handle_question(self, ev: Event) -> None:
        """Dispatch a question to ``on_question`` or auto-pick the first option."""
        assert self._manager is not None
        manager = self._manager
        agent_id = self._agent_id
        question = ev.question

        def respond(answer: Any) -> None:
            if isinstance(answer, QuestionAnswer):
                manager.resume(
                    agent_id,
                    text=answer.custom_text or "",
                    selections=list(answer.selections) if answer.selections else None,
                )
            elif isinstance(answer, str):
                manager.resume(agent_id, text=answer)
            else:
                # Best-effort coercion for unknown answer shapes.
                manager.resume(agent_id, text=str(answer))

        if self._question_callback is not None:
            self._question_callback(question, respond)
            return

        # No callback: auto-pick the first option (mirrors the C++ smoke +
        # chat_demo). Populate both text and selected_values like ``answerFor``.
        if question is not None and question.options:
            opt = question.options[0]
            label = opt.label or opt.value
            value = opt.value or opt.label
            manager.resume(agent_id, text=label, selections=[value])
        else:
            manager.resume(agent_id, text="ok")

    def _handle_permission(self, ev: Event) -> None:
        """Resolve a permission event explicitly; default to deny."""
        assert self._manager is not None
        request = ev.permission
        tool_call = request.tool_call if request is not None else None
        tool_name = tool_call.name if tool_call is not None else ""
        tool_input = tool_call.input if tool_call is not None else ""

        decision: Any = PermissionDecision.deny(
            "No permission callback registered"
        )
        if self._permission_callback is not None:
            decision = self._permission_callback(tool_name, tool_input)

        allow = False
        if isinstance(decision, PermissionDecision):
            allow = decision.behavior == PermissionBehavior.ALLOW
        elif isinstance(decision, bool):
            allow = decision
        elif isinstance(decision, str):
            allow = decision.strip().lower() in {"allow", "yes", "y"}

        value = "allow" if allow else "deny"
        self._manager.resume(self._agent_id, text=value, selections=[value])

    def _emit(self, msg: SDKMessage) -> None:
        if self._message_callback is not None:
            self._message_callback(msg)

    @staticmethod
    def _submit_detail(status: SubmitStatus) -> str:
        if status == SubmitStatus.BUSY:
            return "agent is busy; finish or cancel the current turn first"
        if status == SubmitStatus.AGENT_NOT_FOUND:
            return "agent id not known to the engine"
        if status == SubmitStatus.STOPPED:
            return "engine has been stopped"
        return "no detail"

    # =========================================================================
    # Message history (locally accumulated — no native history API)
    # =========================================================================

    def get_messages(self) -> List[SDKMessage]:
        """Return the locally-accumulated message log.

        There is no native message-history API; this log is built from observed
        events (progress / tool / result) plus the user inputs recorded at each
        :meth:`query` call.
        """
        self._ensure_alive()
        return list(self._messages)

    def clear_messages(self) -> None:
        """True reset: destroy the current agent and create a fresh one.

        Because there is no native history-clear API, and a fresh agent also
        means a fresh server-side conversation history, we destroy + recreate
        the agent (with the same config/credentials) to give a genuinely blank
        slate — rather than only clearing the observed-side log while the agent
        remembers prior turns. The local log is reset too.
        """
        self._ensure_alive()
        assert self._manager is not None
        try:
            self._manager.destroy_agent(self._agent_id)
        except Exception:
            # Best-effort teardown; proceed to create a fresh agent regardless.
            pass
        self._agent_id = self._manager.create_agent(
            self._config,
            api_key=self._api_key,
            base_url=self._base_url,
            model=self._model,
        )
        self._messages = []

    # =========================================================================
    # Lifecycle
    # =========================================================================

    def close(self) -> None:
        """Stop the underlying manager and release native resources."""
        if getattr(self, "_closed", True):
            return
        self._closed = True
        manager = getattr(self, "_manager", None)
        if manager is not None:
            try:
                manager.stop()
            except Exception:  # pragma: no cover - defensive
                pass
        self._manager = None

    def _ensure_alive(self) -> None:
        if getattr(self, "_closed", True) or self._manager is None:
            raise EngineStoppedError("Engine has been closed")

    def __enter__(self) -> "Engine":
        return self

    def __exit__(self, exc_type, exc_val, exc_tb) -> None:
        self.close()

    def __del__(self) -> None:
        try:
            self.close()
        except Exception:  # pragma: no cover - defensive
            pass

    def __repr__(self) -> str:
        closed = getattr(self, "_closed", True)
        return (
            f"Engine(agent_id='{getattr(self, '_agent_id', '')}', "
            f"closed={closed})"
        )
