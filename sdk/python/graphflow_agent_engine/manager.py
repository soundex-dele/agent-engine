"""Async-surface ``Manager`` — a Pythonic wrapper around the native
``AgentEngineApi`` facade.

Mirrors ``agent_workflow_sdk/client.py``: the native engine produces events on
its worker thread; the single subscribed handler converts each to a Python
:class:`~graphflow_agent_engine.types.Event` and pushes it into a thread-safe
``queue.Queue``. Callers consume via :meth:`poll_events` (non-blocking batch
drain, GUI-friendly) or :meth:`wait_for_event` (blocking, used by the sync
:class:`~graphflow_agent_engine.engine.Engine`). The handler never blocks the
engine worker — it only converts and enqueues.

Lifecycle: ``stop()`` unsubscribes the held ``ApiSubscription`` FIRST (the GIL
is held on the Python thread calling it — required before native teardown
drops the Python callback, see the lifetime note atop ``agent_engine_bindings.cpp``)
and then calls ``native.stop()``.
"""

from __future__ import annotations

import json
import queue
import threading
from typing import List, Optional, Type, TypeVar

from ._converter import (
    answer_to_native,
    create_result_from_native,
    credentials_to_native,
    event_from_native,
    op_status_from_native,
    request_to_native,
    tool_definition_to_native,
)
from ._native_loader import load_native
from .exceptions import (
    AgentEngineError,
    ConfigValidationError,
    EngineStoppedError,
    MissingApiKeyError,
)
from .types import (
    CancelStatus,
    CreateStatus,
    DestroyStatus,
    EngineConfig,
    Event,
    ErrorCode,
    EventType,
    ResumeStatus,
    SubmitStatus,
    ToolContext,
    ToolDefinition,
    ToolExecutionResult,
)

_E = TypeVar("_E")


def _to_enum(enum_cls: Type[_E], value: str, default: _E) -> _E:
    """Map a status string back to its enum member, with a fallback."""
    for member in enum_cls:  # type: ignore[attr-defined]
        if member.value == value:  # type: ignore[attr-defined]
            return member
    return default


class Manager:
    """Async, queue-based wrapper around the native ``AgentEngineApi``.

    Usage::

        with Manager() as mgr:
            agent_id = mgr.create_agent(config, api_key="...")
            mgr.submit(agent_id, "Hello")
            for ev in mgr.poll_events():
                ...
    """

    def __init__(self) -> None:
        try:
            self._native_module = load_native()
        except AgentEngineError:
            raise
        except Exception as exc:  # pragma: no cover - defensive
            raise AgentEngineError(f"native module unavailable: {exc}") from exc

        self._api = self._native_module.AgentEngineApi()
        self._event_queue: "queue.Queue[Event]" = queue.Queue()
        self._lock = threading.Lock()
        self._stopped = False
        self._subscription = None  # type: ignore[assignment]
        # Subscribe ONE handler up-front (per the design spec). The handler is
        # the only event outlet; it converts + enqueues, nothing more.
        self._install_handler()

    # ------------------------------------------------------------------------
    # Event subscription
    # ------------------------------------------------------------------------

    def _install_handler(self) -> None:
        def on_event(native_event) -> None:
            try:
                ev = event_from_native(native_event)
            except Exception as exc:
                # Never let a conversion error propagate into the C++ worker
                # thread — synthesize a failed event so it is still observable.
                ev = Event(
                    type=EventType.FAILED.value,
                    error_code=ErrorCode.INTERNAL.value,
                    error_message=f"SDK event conversion error: {exc}",
                )
            self._event_queue.put(ev)

        self._subscription = self._api.subscribe(on_event)

    # ------------------------------------------------------------------------
    # Lifecycle guards
    # ------------------------------------------------------------------------

    def _ensure_alive(self) -> None:
        if self._stopped or self._api is None:
            raise EngineStoppedError("Manager has been stopped")

    # ------------------------------------------------------------------------
    # Agent lifecycle
    # ------------------------------------------------------------------------

    def register_tool(self, definition: ToolDefinition, callback):
        """Register a Python callback tool before creating the first agent.

        The callback is invoked as ``callback(arguments_dict, ToolContext)``.
        It may return any JSON-serializable value or ``ToolExecutionResult``.
        """
        self._ensure_alive()
        native_definition = tool_definition_to_native(definition)
        native_module = self._native_module

        def native_callback(input_json, native_context):
            arguments = json.loads(input_json or "{}")
            context = ToolContext(
                request_id=int(getattr(native_context, "request_id", 0)),
                cancellation_requested=bool(
                    getattr(native_context, "cancellation_requested", False)
                ),
            )
            value = callback(arguments, context)
            native_result = native_module.ApiToolResult()
            if isinstance(value, ToolExecutionResult):
                native_result.success = value.success
                native_result.result_json = json.dumps(
                    value.result, ensure_ascii=False
                )
                native_result.error_message = value.error_message
            else:
                native_result.success = True
                native_result.result_json = json.dumps(value, ensure_ascii=False)
            return native_result

        result = self._api.register_tool(native_definition, native_callback)
        status = result.status.name
        if status != "accepted":
            raise AgentEngineError(
                result.error_message or f"register_tool failed: {status}"
            )
        return callback

    def tool(self, **definition_kwargs):
        """Decorator form of :meth:`register_tool`."""
        definition = ToolDefinition(**definition_kwargs)

        def decorate(callback):
            self.register_tool(definition, callback)
            return callback

        return decorate

    def create_agent(
        self,
        config: EngineConfig,
        *,
        api_key: str = "",
        base_url: str = "",
        model: str = "",
    ) -> str:
        """Create an agent and return its id.

        Raises :class:`MissingApiKeyError` / :class:`ConfigValidationError` /
        :class:`EngineStoppedError` on the corresponding fatal statuses; other
        unexpected statuses raise :class:`AgentEngineError`.
        """
        self._ensure_alive()
        creds = credentials_to_native(api_key, base_url, model)
        # Inject the model into the config JSON so the real-path parser is
        # satisfied (AgentConfig::fromJson requires a non-empty openai.model
        # when fake_provider is false). native.create_agent releases the GIL.
        result = self._api.create_agent(config.to_json(model=model), creds)
        status_str, agent_id, err = create_result_from_native(result)
        if status_str == CreateStatus.ACCEPTED.value:
            return agent_id
        if status_str == CreateStatus.MISSING_API_KEY.value:
            raise MissingApiKeyError(err or "Missing API key for the selected provider")
        if status_str == CreateStatus.CONFIGURATION_ERROR.value:
            raise ConfigValidationError(err or "Agent configuration validation failed")
        if status_str == CreateStatus.STOPPED.value:
            raise EngineStoppedError(err or "Agent engine is stopped")
        raise AgentEngineError(
            f"create_agent failed: status={status_str} ({err or 'no detail'})"
        )

    def destroy_agent(self, agent_id: str) -> DestroyStatus:
        self._ensure_alive()
        result = self._api.destroy_agent(agent_id)
        return _to_enum(
            DestroyStatus, op_status_from_native(result), DestroyStatus.STOPPED
        )

    def submit(
        self,
        agent_id: str,
        text: str,
        *,
        system_prompt: str = "",
        preload_skills: Optional[List[str]] = None,
    ) -> SubmitStatus:
        self._ensure_alive()
        request = request_to_native(
            text,
            system_prompt=system_prompt,
            preload_skills=preload_skills,
        )
        result = self._api.submit(agent_id, request)
        return _to_enum(
            SubmitStatus, op_status_from_native(result), SubmitStatus.STOPPED
        )

    def resume(
        self,
        agent_id: str,
        *,
        text: str = "",
        selections: Optional[List[str]] = None,
    ) -> ResumeStatus:
        """Resume a paused turn with a user answer.

        ``text`` is a free-form answer; ``selections`` is a list of selected
        option values (mirrors ``ApiUserAnswer.text`` / ``.selectedValues``).
        Both may be supplied together (the C++ smoke populates both).
        """
        self._ensure_alive()
        native_answer = answer_to_native(text, selections)
        result = self._api.resume(agent_id, native_answer)
        return _to_enum(
            ResumeStatus, op_status_from_native(result), ResumeStatus.STOPPED
        )

    def cancel(self, agent_id: str) -> CancelStatus:
        self._ensure_alive()
        result = self._api.cancel(agent_id)
        return _to_enum(
            CancelStatus, op_status_from_native(result), CancelStatus.STOPPED
        )

    # ------------------------------------------------------------------------
    # Event consumption
    # ------------------------------------------------------------------------

    def poll_events(self, max_events: Optional[int] = None) -> List[Event]:
        """Drain the queue non-blocking; return up to ``max_events`` events."""
        out: List[Event] = []
        while True:
            if max_events is not None and len(out) >= max_events:
                break
            try:
                out.append(self._event_queue.get_nowait())
            except queue.Empty:
                break
        return out

    def wait_for_event(self, timeout: Optional[float] = None) -> Optional[Event]:
        """Block (up to ``timeout`` seconds) for the next event.

        ``timeout=None`` blocks indefinitely until an event arrives. Returns
        ``None`` only on timeout. Used by the sync
        :class:`~graphflow_agent_engine.engine.Engine` to block its query loop;
        the native engine has its own internal turn timeout that emits a
        terminal event, so indefinite blocking is safe in practice.
        """
        self._ensure_alive()
        try:
            if timeout is None:
                return self._event_queue.get()
            return self._event_queue.get(timeout=timeout)
        except queue.Empty:
            return None

    # ------------------------------------------------------------------------
    # Teardown
    # ------------------------------------------------------------------------

    def stop(self) -> None:
        """Stop the engine.

        Order matters: unsubscribe the Python callback FIRST (the GIL is held
        on this Python thread, so the captured ``py::function`` is safely
        destroyed), then call ``native.stop()`` which tears down the worker.
        """
        with self._lock:
            if self._stopped:
                return
            self._stopped = True

        if self._subscription is not None:
            try:
                self._subscription.unsubscribe()
            except Exception:
                pass
            self._subscription = None

        if self._api is not None:
            try:
                self._api.stop()
            except Exception:
                pass
            self._api = None

    def __enter__(self) -> "Manager":
        return self

    def __exit__(self, exc_type, exc_val, exc_tb) -> None:
        self.stop()

    def __del__(self) -> None:
        try:
            self.stop()
        except Exception:  # pragma: no cover - defensive
            pass
