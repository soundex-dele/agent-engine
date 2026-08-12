"""Public API for ``graphflow_agent_engine``.

Eagerly exports the pure-Python types and exceptions, plus the native-backed
sync :class:`Engine` and async :class:`Manager` (which require the compiled
``_agent_engine_native`` extension). Importing this package will attempt to
load the native module at ``Engine`` / ``Manager`` construction time, not at
``import`` time — so ``import graphflow_agent_engine`` itself succeeds even
before the binding is built, and the typed exception surfaces only on first
use.
"""

from __future__ import annotations

# --- Eager: pure-Python types & exceptions (no native dependency) ---
from .exceptions import (
    AgentEngineError,
    ConfigValidationError,
    EngineStoppedError,
    MissingApiKeyError,
    QueryFailedError,
)
from .types import (
    CancelStatus,
    CreateStatus,
    DestroyStatus,
    ErrorCode,
    EngineConfig,
    Event,
    EventHandler,
    EventQuestion,
    EventQuestionOption,
    EventPermission,
    EventToolCall,
    EventUsage,
    EventType,
    MessageCallback,
    PermissionBehavior,
    PermissionCallback,
    PermissionDecision,
    ProgressCategory,
    QueryResult,
    QueryStatus,
    QuestionAnswer,
    QuestionCallback,
    QuestionOption,
    ResumeStatus,
    SDKMessage,
    SubmitStatus,
    TokenUsage,
    ToolCallStatus,
    ToolCallback,
    ToolContext,
    ToolDefinition,
    ToolExecutionResult,
    ToolPermissionLevel,
)

# --- Native-backed surfaces (engine.py / manager.py now exist) ---
from .engine import Engine
from .manager import Manager


def initialize_logging(level: str = "info", pattern: str = "") -> None:
    """Initialize the process-global C++ logger so engine logs flow to console.

    The engine's ``LOG_*`` calls route through a singleton that is a no-op
    until initialized, so the SDK is silent by default. Call this once at
    startup (before constructing an :class:`Engine`/:class:`Manager`) to enable
    logging. Idempotent.

    Args:
        level: 'trace'|'debug'|'info'|'warn'|'error'|'critical'
            (case-insensitive; 'warning' also accepted).
        pattern: optional spdlog format override (empty → default).
    """
    from ._native_loader import load_native

    mod = load_native()
    name = (level or "info").lower()
    mapping = {
        "trace": mod.LogLevel.trace,
        "debug": mod.LogLevel.debug,
        "info": mod.LogLevel.info,
        "warn": mod.LogLevel.warn,
        "warning": mod.LogLevel.warn,
        "error": mod.LogLevel.error,
        "critical": mod.LogLevel.critical,
    }
    if name not in mapping:
        raise ValueError(
            f"unknown log level {level!r}; expected one of {sorted(mapping)}"
        )
    mod.initialize_logging(level=mapping[name], pattern=pattern)

__all__ = [
    # Config / value types
    "EngineConfig",
    "QueryResult",
    "QueryStatus",
    "SDKMessage",
    "TokenUsage",
    "QuestionOption",
    "QuestionAnswer",
    "PermissionDecision",
    "PermissionBehavior",
    "ToolDefinition",
    "ToolContext",
    "ToolExecutionResult",
    "ToolPermissionLevel",
    "Event",
    "EventQuestion",
    "EventQuestionOption",
    "EventPermission",
    "EventToolCall",
    "EventUsage",
    # Enums
    "EventType",
    "ProgressCategory",
    "ToolCallStatus",
    "ErrorCode",
    "CreateStatus",
    "SubmitStatus",
    "ResumeStatus",
    "CancelStatus",
    "DestroyStatus",
    # Callback aliases
    "MessageCallback",
    "QuestionCallback",
    "EventHandler",
    "PermissionCallback",
    "ToolCallback",
    # Exceptions
    "AgentEngineError",
    "MissingApiKeyError",
    "ConfigValidationError",
    "EngineStoppedError",
    "QueryFailedError",
    # Native-backed runtime surfaces
    "Engine",
    "Manager",
    # Logging
    "initialize_logging",
]

__version__ = "0.1.0"
