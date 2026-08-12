"""Pure-Python data types for ``graphflow_agent_engine``.

These mirror the flat POD types exposed by the C++ ``agent_engine_api``
facade (``engine/agent_engine/api/include/agent_engine/api/agent_engine_api.h``)
and the config JSON shape documented in
``engine/agent_engine/include/agent_engine/agent_config.h``.

Pure dataclasses + enums only — no native dependency. Importing this module
must never require the compiled ``_agent_engine_native`` extension, so the
types layer can be used (and unit-tested) before the binding exists.
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from enum import Enum
from typing import Any, Callable, Dict, List, Optional

# ============================================================================
# Enums
# ============================================================================


class QueryStatus(Enum):
    """Terminal status of a synchronous ``Engine.query()`` call."""

    COMPLETED = "completed"
    FAILED = "failed"
    CANCELLED = "cancelled"


class PermissionBehavior(Enum):
    """Decision returned by an ``on_permission`` callback."""

    ALLOW = "allow"
    DENY = "deny"
    PROMPT_USER = "prompt_user"


class ToolPermissionLevel(Enum):
    """Permission level assigned to a Python-registered tool."""

    SAFE = "safe"
    READ_WRITE = "read_write"
    EXECUTION = "execution"
    NETWORK = "network"
    DANGEROUS = "dangerous"


class EventType(Enum):
    """String-valued mirror of C++ ``ApiEventType``.

    Maps 1:1 to ``agent_engine::api::ApiEventType`` (Created/Started/Progress/
    Question/ToolStart/ToolEnd/CancelRequested/Cancelled/Completed/Failed/
    Destroyed). The string values are the snake_case names consumed by the
    Python converter and user code.
    """

    CREATED = "created"
    DESTROYED = "destroyed"
    STARTED = "started"
    PROGRESS = "progress"
    QUESTION = "question"
    PERMISSION = "permission"
    TOOL_START = "tool_start"
    TOOL_END = "tool_end"
    CANCEL_REQUESTED = "cancel_requested"
    CANCELLED = "cancelled"
    COMPLETED = "completed"
    FAILED = "failed"


class ProgressCategory(Enum):
    """String-valued mirror of C++ ``ApiProgressCategory``."""

    THINKING = "thinking"
    CONTENT = "content"
    TOOL = "tool"
    COMPACT = "compact"
    SKILL = "skill"
    PERSISTENCE = "persistence"
    WARNING = "warning"


class ToolCallStatus(Enum):
    """String-valued mirror of C++ ``ApiToolCallStatus``."""

    SUCCEEDED = "succeeded"
    FAILED = "failed"
    CANCELLED = "cancelled"


class ErrorCode(Enum):
    """String-valued mirror of C++ ``ApiErrorCode``."""

    NONE = "none"
    CONFIGURATION = "configuration"
    MISSING_API_KEY = "missing_api_key"
    INVALID_WORKFLOW = "invalid_workflow"
    TRANSPORT = "transport"
    CANCELLED = "cancelled"
    STOPPED = "stopped"
    INTERNAL = "internal"


# ----------------------------------------------------------------------------
# Operation status enums — mirror the C++ Api{Create,Submit,Resume,Cancel,
# Destroy}Status enumerations. String values are lowercased enum names so the
# converter can map native ints → these values, and user code can compare
# against readable strings.
# ----------------------------------------------------------------------------


class CreateStatus(Enum):
    """Mirror of ``agent_engine::api::ApiCreateStatus``."""

    ACCEPTED = "accepted"                 # ApiCreateStatus::Accepted
    STOPPED = "stopped"                   # ApiCreateStatus::Stopped
    CONFIGURATION_ERROR = "configuration_error"  # ::ConfigurationError
    MISSING_API_KEY = "missing_api_key"   # ::MissingApiKey
    INTERNAL_ERROR = "internal_error"     # ::InternalError


class SubmitStatus(Enum):
    """Mirror of ``agent_engine::api::ApiSubmitStatus``."""

    ACCEPTED = "accepted"          # ApiSubmitStatus::Accepted
    BUSY = "busy"                  # ApiSubmitStatus::Busy
    STOPPED = "stopped"            # ApiSubmitStatus::Stopped
    AGENT_NOT_FOUND = "agent_not_found"  # ::AgentNotFound


class ResumeStatus(Enum):
    """Mirror of ``agent_engine::api::ApiResumeStatus``."""

    ACCEPTED = "accepted"                   # ApiResumeStatus::Accepted
    NOT_WAITING_FOR_USER = "not_waiting_for_user"  # ::NotWaitingForUser
    ALREADY_RESOLVED = "already_resolved"   # ::AlreadyResolved
    CANCELLED = "cancelled"                 # ::Cancelled
    STOPPED = "stopped"                     # ::Stopped
    AGENT_NOT_FOUND = "agent_not_found"     # ::AgentNotFound


class CancelStatus(Enum):
    """Mirror of ``agent_engine::api::ApiCancelStatus``."""

    ACCEPTED = "accepted"          # ApiCancelStatus::Accepted
    NOT_RUNNING = "not_running"    # ApiCancelStatus::NotRunning
    STOPPED = "stopped"            # ApiCancelStatus::Stopped
    AGENT_NOT_FOUND = "agent_not_found"  # ::AgentNotFound


class DestroyStatus(Enum):
    """Mirror of ``agent_engine::api::ApiDestroyStatus``."""

    ACCEPTED = "accepted"          # ApiDestroyStatus::Accepted
    AGENT_NOT_FOUND = "agent_not_found"  # ::AgentNotFound
    STOPPED = "stopped"            # ::DestroyStatus::Stopped


# ============================================================================
# Token / question / permission value types
# ============================================================================


@dataclass
class TokenUsage:
    """LLM token accounting (mirror of ``ApiTokenUsage``)."""

    prompt_tokens: int = 0
    completion_tokens: int = 0
    total_tokens: int = 0

    def __repr__(self) -> str:
        return (
            f"TokenUsage(prompt={self.prompt_tokens}, "
            f"completion={self.completion_tokens}, total={self.total_tokens})"
        )


@dataclass
class QuestionOption:
    """A single selectable option for a mid-turn user question.

    ``preview`` is optional and unused by the v1 facade (``ApiQuestionOption``
    carries label/value/description); kept for chat_demo parity.
    """

    label: str = ""
    description: str = ""
    preview: str = ""

    def __repr__(self) -> str:
        return f"QuestionOption(label='{self.label}')"


@dataclass
class QuestionAnswer:
    """A user's answer to a mid-turn question (mirror of ``ApiUserAnswer``).

    Carried to ``Manager.resume`` / the ``respond`` callback in
    ``Engine.on_question``.
    """

    selections: List[str] = field(default_factory=list)
    custom_text: str = ""
    is_custom: bool = False

    def to_string(self) -> str:
        if self.is_custom:
            return self.custom_text
        return ",".join(self.selections)

    def __repr__(self) -> str:
        return f"QuestionAnswer({self.to_string()})"


@dataclass
class PermissionDecision:
    """Result of an ``on_permission`` callback.

    ``ALLOW`` resumes and executes the paused tool call. ``DENY`` resumes the
    turn with a tool-level permission error. ``PROMPT_USER`` is treated as a
    denial because the callback is already handling the user prompt.
    """

    behavior: PermissionBehavior = PermissionBehavior.ALLOW
    reason: str = ""

    @staticmethod
    def allow(reason: str = "") -> "PermissionDecision":
        return PermissionDecision(PermissionBehavior.ALLOW, reason)

    @staticmethod
    def deny(reason: str = "Permission denied") -> "PermissionDecision":
        return PermissionDecision(PermissionBehavior.DENY, reason)

    @staticmethod
    def prompt_user(reason: str = "User confirmation required") -> "PermissionDecision":
        return PermissionDecision(PermissionBehavior.PROMPT_USER, reason)

    def __repr__(self) -> str:
        return f"PermissionDecision(behavior='{self.behavior.value}')"


@dataclass
class ToolDefinition:
    """Definition advertised to the LLM for a Python callback tool."""

    name: str
    description: str
    input_schema: Dict[str, Any]
    permission: ToolPermissionLevel = ToolPermissionLevel.SAFE
    concurrency_safe: bool = False
    read_only: bool = False


@dataclass
class ToolContext:
    """Execution metadata passed to a Python tool callback."""

    request_id: int = 0
    cancellation_requested: bool = False


@dataclass
class ToolExecutionResult:
    """Optional explicit result shape returned by a Python tool callback."""

    success: bool = True
    result: Any = None
    error_message: str = ""


# ============================================================================
# Sync-surface message + result types
# ============================================================================


@dataclass
class SDKMessage:
    """A single chat-style message produced by the sync ``Engine``.

    ``type`` follows the chat_demo taxonomy: ``progress`` / ``tool_use`` /
    ``tool_result`` / ``result`` / ``system``. ``subtype`` qualifies progress
    (e.g. ``thinking`` / ``content`` / ``tool``).
    """

    type: str = ""
    subtype: str = ""
    content: str = ""
    tool_name: str = ""
    tool_input: str = ""
    tool_use_id: str = ""
    is_error: bool = False
    error_message: str = ""

    @property
    def is_tool_message(self) -> bool:
        return self.type in ("tool_use", "tool_result")

    def __repr__(self) -> str:
        content_preview = (
            self.content[:60] + "..." if len(self.content) > 60 else self.content
        )
        return f"SDKMessage(type='{self.type}', content='{content_preview}')"


@dataclass
class QueryResult:
    """Terminal result of ``Engine.query()``.

    Per the design spec, ``query()`` never raises for terminal states — a
    FAILED/CANCELLED run is reported via ``status`` + ``error_message``.
    Only transport / unexpected errors raise.
    """

    status: QueryStatus = QueryStatus.COMPLETED
    final_answer: str = ""
    error_message: str = ""
    token_usage: TokenUsage = field(default_factory=TokenUsage)
    duration_ms: int = 0
    query_id: str = ""

    @property
    def success(self) -> bool:
        return self.status == QueryStatus.COMPLETED

    def __repr__(self) -> str:
        answer_preview = (
            self.final_answer[:80] + "..."
            if len(self.final_answer) > 80
            else self.final_answer
        )
        return (
            f"QueryResult(id='{self.query_id}', status={self.status.value}, "
            f"answer='{answer_preview}')"
        )


# ============================================================================
# Async-surface event types (mirror ApiEvent + nested structs)
# ============================================================================


@dataclass
class EventUsage:
    """Token usage carried on a terminal ``Completed`` event."""

    prompt_tokens: int = 0
    completion_tokens: int = 0
    total_tokens: int = 0


@dataclass
class EventQuestionOption:
    """One option of a ``Question`` event (mirror of ``ApiQuestionOption``)."""

    label: str = ""
    value: str = ""
    description: str = ""


@dataclass
class EventQuestion:
    """A mid-turn user question (mirror of ``ApiQuestion``)."""

    header: str = ""
    question: str = ""
    options: List[EventQuestionOption] = field(default_factory=list)


@dataclass
class EventPermission:
    """A tool call waiting for an explicit allow/deny decision."""

    tool_call: "EventToolCall" = field(default_factory=lambda: EventToolCall())
    level: str = "safe"
    reason: str = ""


@dataclass
class EventToolCall:
    """Tool-call snapshot from ``ToolStart`` / ``ToolEnd`` events.

    Mirror of ``ApiToolCall``: ``result`` is a JSON string filled on ToolEnd;
    ``status`` / ``error_message`` likewise apply to ToolEnd.
    """

    id: str = ""
    name: str = ""
    input: str = ""
    result: str = ""
    status: str = ToolCallStatus.SUCCEEDED.value
    error_message: str = ""


@dataclass
class Event:
    """Flat projection of an internal ``AgentEvent`` (mirror of ``ApiEvent``).

    Delivered to ``Manager.subscribe`` handlers and returned from
    ``Manager.poll_events``. Field types follow the design spec: ``type`` is a
    str holding an :class:`EventType` value; ``progress_category`` and
    ``error_code`` likewise hold the corresponding enum string values. Only
    the subset of fields relevant to ``type`` is populated for a given event.
    """

    agent_id: str = ""
    type: str = ""
    content: str = ""
    progress_category: str = ProgressCategory.CONTENT.value
    tool_call_id: str = ""
    query_id: str = ""
    question: Optional[EventQuestion] = None
    permission: Optional[EventPermission] = None
    tool_call: Optional[EventToolCall] = None
    usage: Optional[EventUsage] = None
    error_code: str = ErrorCode.NONE.value
    error_message: str = ""
    request_id: int = 0

    def __repr__(self) -> str:
        content_preview = (
            self.content[:60] + "..." if len(self.content) > 60 else self.content
        )
        return f"Event(agent_id='{self.agent_id}', type='{self.type}', content='{content_preview}')"


# ============================================================================
# EngineConfig — behavior config; serializes to AgentConfig::fromJson JSON.
# ============================================================================


@dataclass
class EngineConfig:
    """Behavior configuration for an agent.

    Credentials (api_key / base_url / model override) are intentionally NOT
    stored here — per the design spec they are injected separately at
    ``createAgent`` time (``Engine.__init__`` / ``Manager.create_agent``).
    This dataclass only carries behavior fields and knows how to serialize
    itself to the JSON shape ``AgentConfig::fromJson`` expects (see the big
    comment block in ``engine/agent_engine/include/agent_engine/agent_config.h``).
    """

    # --- Agent loop / lifecycle ---
    max_turns: int = 100
    timeout_seconds: int = 300
    max_tool_rounds: int = 300
    max_agent_depth: int = 5

    # --- History ---
    max_history_rounds: int = 50
    enable_auto_compact: bool = True

    # --- LLM (provider/model/base_url come in via Credentials too; these are
    #     the behavior-side passthroughs baked into config) ---
    default_provider: str = "openai"
    enable_streaming: bool = False
    llm_base_url: str = ""
    llm_model: str = ""

    # --- Tools / permissions ---
    # False by default => tools.permissions=false => the factory sets
    # PermissionManager bypass mode ON, so tools run without permission events.
    # Set True to enforce SAFE vs. prompt-level tool permissions.
    enable_permissions: bool = True

    # --- Skills ---
    enable_skills: bool = True
    preload_skills: List[str] = field(default_factory=list)
    # Empty string => the engine resolves the default ~/.graphflow/skills
    # (USERPROFILE on Windows, HOME elsewhere) at create time. Set explicitly
    # to load skills from a different directory.
    skills_directory: str = ""

    # --- Prompt / environment ---
    system_prompt: str = ""
    working_directory: str = ""

    # --- Testing ---
    fake_provider: bool = False

    # --- Workflow ---
    workflow_config_file: str = ""

    def __repr__(self) -> str:
        return (
            f"EngineConfig(provider='{self.default_provider}', "
            f"model='{self.llm_model}', fake={self.fake_provider})"
        )

    def _resolved_model(self, model: str) -> str:
        """The model written into the config JSON.

        An explicit override (typically the ``Credentials.model`` passed to
        ``Engine``/``Manager.create_agent``) wins; otherwise the dataclass's
        ``llm_model``. Required because ``AgentConfig::fromJson`` mandates a
        non-empty ``openai.model`` on the real (non-fake) path — even when an
        ``llm`` block is present. The facade also receives the model via
        ``Credentials`` for the factory-time override, but the *parser* needs
        it inside the JSON.
        """
        return model or self.llm_model

    def to_dict(self, model: str = "") -> Dict[str, Any]:
        """Build the snake_case config dict consumed by ``AgentConfig::fromJson``.

        Emits the legacy ``openai`` block (required on the real path) plus the
        documented nested blocks (``llm`` / ``agent`` / ``tools`` / ``skills`` /
        ``history`` / ``workflow``) and top-level ``fake_provider`` /
        ``system_instruction``. The ``llm`` block takes precedence at the
        factory; both ``openai.model`` and ``llm.model`` carry the resolved
        model. Fields without an explicit EngineConfig mapping are omitted so
        C++ defaults apply.
        """
        resolved = self._resolved_model(model)
        return {
            "fake_provider": self.fake_provider,
            # Legacy openai block — AgentConfig::fromJson requires it on the
            # real path (openai.model non-empty when fake_provider is false).
            "openai": {
                "model": resolved,
            },
            "llm": {
                "provider": self.default_provider,
                "model": resolved,
                "base_url": self.llm_base_url,
                "streaming": self.enable_streaming,
            },
            "agent": {
                "max_tool_rounds": self.max_tool_rounds,
                "max_agent_depth": self.max_agent_depth,
                "max_turns": self.max_turns,
                "timeout_ms": self.timeout_seconds * 1000,
            },
            "tools": {
                "permissions": self.enable_permissions,
            },
            "skills": {
                "enabled": self.enable_skills,
                "directory": self.skills_directory,
                "preload": list(self.preload_skills),
            },
            "history": {
                "max_rounds": self.max_history_rounds,
                "auto_compact": self.enable_auto_compact,
            },
            "system_instruction": self.system_prompt,
            "workflow": {
                "config_file": self.workflow_config_file,
            },
        }

    def to_json(self, model: str = "") -> str:
        """Serialize to the JSON string shape ``AgentConfig::fromJson`` expects.

        ``model`` (typically the Credentials.model) is injected into the
        ``openai.model`` / ``llm.model`` fields so the real-path parser is
        satisfied; omit it to use ``llm_model``.
        """
        return json.dumps(self.to_dict(model=model), ensure_ascii=False)


# ============================================================================
# Callback type aliases
# ============================================================================

MessageCallback = Callable[[SDKMessage], None]
QuestionCallback = Callable[[Any, Callable[[QuestionAnswer], None]], None]
PermissionCallback = Callable[[str, str], PermissionDecision]
ToolCallback = Callable[[Dict[str, Any], ToolContext], Any]
EventHandler = Callable[[Event], None]
