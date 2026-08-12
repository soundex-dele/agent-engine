"""Exception hierarchy for ``graphflow_agent_engine``.

Per the design spec's "错误处理" section:

- Fatal errors (missing API key, config validation failure, engine already
  stopped) are raised as typed exceptions — ``Engine.__init__`` lets them
  propagate.
- Non-fatal operation results (submit/resume/cancel/destroy) are returned as
  status enums, not raised.
- ``query()`` terminal states are returned as ``QueryResult`` (FAILED /
  CANCELLED), not raised. Only transport / unexpected errors raise.
"""

from __future__ import annotations


class AgentEngineError(Exception):
    """Base class for all ``graphflow_agent_engine`` errors."""


class MissingApiKeyError(AgentEngineError):
    """No API key available for the selected provider.

    Raised when neither an explicit credential nor the matching environment
    variable (``ANTHROPIC_API_KEY`` / ``OPENAI_API_KEY``) is present, and the
    config does not select the fake provider. Mirrors
    ``ApiErrorCode::MissingApiKey`` / ``ApiCreateStatus::MissingApiKey``.
    """


class ConfigValidationError(AgentEngineError):
    """The supplied ``EngineConfig`` / config JSON failed validation.

    Mirrors ``ApiErrorCode::Configuration`` /
    ``ApiCreateStatus::ConfigurationError``.
    """


class EngineStoppedError(AgentEngineError):
    """The underlying engine has been stopped and rejects further operations.

    Mirrors the ``*Status::Stopped`` results and ``ApiErrorCode::Stopped``.
    """


class QueryFailedError(AgentEngineError):
    """A query failed unexpectedly (transport or other non-terminal error).

    Note that a normal FAILED *terminal event* is surfaced via
    ``QueryResult(status=FAILED)`` and does NOT raise. This exception is for
    unexpected failures outside the event stream.
    """
