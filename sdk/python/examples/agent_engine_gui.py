"""PySide6 chat demo for ``graphflow_agent_engine``.

Single-window chat app: top config bar (Fake / OpenAI / Anthropic, model,
base URL, API key, workflow path, create/destroy, agent id + state), middle
message area (with live streaming of ``progress`` events into a single
assistant line), a question card that appears on a mid-turn ``question`` event
(single-select checkboxes + custom text + Send Answer), and a bottom input
with Send/Cancel.

A ``QTimer`` polls :meth:`Manager.poll_events` every 30 ms on the Qt main
thread and routes each :class:`Event` to the :class:`GuiController`, then
renders it. This mirrors ``agent_workflow_sdk``'s GUI but targets the
``graphflow_agent_engine`` ``Manager`` + ``Event`` API.

Configuration lives in ``~/.graphflow/settings.json`` (created/updated by this
GUI): provider, model, base_url, api_key, workflow, enable_streaming,
log_level. On startup the GUI loads it and fills the config bar; on Create /
close the current field values are written back so the last setup is
remembered. The API key is read from that file (or the ANTHROPIC_API_KEY /
OPENAI_API_KEY env var as a fallback) and never needs to live in source.

Run:
    python sdk/python/examples/agent_engine_gui.py
"""

from __future__ import annotations

import json
import os
import sys
import urllib.parse
import urllib.request
from pathlib import Path

# Allow running directly: `python examples/agent_engine_gui.py` from sdk/python
# OR from the repo root, without installing the packages. Both
# `graphflow_agent_engine` and `graphflow_agent_engine_gui` live in sdk/python.
_SDK_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _SDK_DIR not in sys.path:
    sys.path.insert(0, _SDK_DIR)

from PySide6.QtCore import Qt, QTimer  # noqa: E402, F401
from PySide6.QtGui import QTextCursor  # noqa: E402
from PySide6.QtWidgets import (  # noqa: E402
    QApplication, QButtonGroup, QCheckBox, QComboBox, QGroupBox,
    QHBoxLayout, QLabel, QLineEdit, QMainWindow, QMessageBox,
    QPlainTextEdit, QPushButton, QVBoxLayout, QWidget)

from graphflow_agent_engine import (  # noqa: E402
    AgentEngineError,
    CancelStatus,
    ConfigValidationError,
    DestroyStatus,
    EngineConfig,
    EventType,
    Manager,
    MissingApiKeyError,
    ResumeStatus,
    SubmitStatus,
    ToolContext,
    ToolDefinition,
    ToolExecutionResult,
    ToolPermissionLevel,
    initialize_logging,
)
from graphflow_agent_engine_gui.controller import GuiController, UiState  # noqa: E402

REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_WORKFLOW = str(
    REPO_ROOT / "examples" / "agent_workflow.json"
)

# User-local settings file. Path.home() resolves to C:\\Users\\<user> on
# Windows and ~ on macOS/Linux, so this is C:\\Users\\admin\\.graphflow\\settings.json
# on the current machine.
SETTINGS_PATH = Path.home() / ".graphflow" / "settings.json"

# Defaults used when the settings file is absent or a key is missing. Seeded to
# a DeepSeek-compatible (OpenAI-shape) setup; the API key is intentionally left
# blank — enter it once in the GUI and it persists in settings.json.
_DEFAULT_SETTINGS = {
    "provider": "openai",
    "model": "deepseek-v4-pro",
    "base_url": "https://api.deepseek.com/v1",
    "api_key": "",
    "workflow": DEFAULT_WORKFLOW,
    "enable_streaming": False,
    "log_level": "info",
}

# Mode combo index → provider string, and the reverse for restoring the combo.
_PROVIDERS = {0: "fake", 1: "openai", 2: "anthropic"}
_PROVIDER_TO_INDEX = {v: k for k, v in _PROVIDERS.items()}


WEATHER_TOOL = ToolDefinition(
    name="QueryWeather",
    description=(
        "Query the current weather for a city using Open-Meteo. "
        "Returns location, temperature, humidity, precipitation, wind, and "
        "a human-readable weather condition."
    ),
    input_schema={
        "type": "object",
        "properties": {
            "city": {
                "type": "string",
                "description": "City name, for example Shanghai or London",
            },
        },
        "required": ["city"],
        "additionalProperties": False,
    },
    permission=ToolPermissionLevel.NETWORK,
    concurrency_safe=True,
    read_only=True,
)


_WEATHER_CODES = {
    0: "clear sky",
    1: "mainly clear",
    2: "partly cloudy",
    3: "overcast",
    45: "fog",
    48: "depositing rime fog",
    51: "light drizzle",
    53: "moderate drizzle",
    55: "dense drizzle",
    61: "slight rain",
    63: "moderate rain",
    65: "heavy rain",
    71: "slight snow",
    73: "moderate snow",
    75: "heavy snow",
    80: "slight rain showers",
    81: "moderate rain showers",
    82: "violent rain showers",
    95: "thunderstorm",
    96: "thunderstorm with slight hail",
    99: "thunderstorm with heavy hail",
}


def _get_json(url: str) -> dict:
    request = urllib.request.Request(
        url, headers={"User-Agent": "GraphFlow-AgentEngine-GUI/1.0"}
    )
    with urllib.request.urlopen(request, timeout=10) as response:
        return json.loads(response.read().decode("utf-8"))


def query_weather(arguments: dict, context: ToolContext):
    """Python callback tool backed by Open-Meteo's keyless public APIs."""
    if context.cancellation_requested:
        return ToolExecutionResult(
            success=False, error_message="Weather query was cancelled"
        )
    city = str(arguments.get("city", "")).strip()
    if not city:
        return ToolExecutionResult(
            success=False, error_message="city must not be empty"
        )

    try:
        geocode_url = "https://geocoding-api.open-meteo.com/v1/search?" + (
            urllib.parse.urlencode(
                {"name": city, "count": 1, "language": "en", "format": "json"}
            )
        )
        locations = _get_json(geocode_url).get("results") or []
        if not locations:
            return ToolExecutionResult(
                success=False, error_message=f"City not found: {city}"
            )
        location = locations[0]

        forecast_url = "https://api.open-meteo.com/v1/forecast?" + (
            urllib.parse.urlencode(
                {
                    "latitude": location["latitude"],
                    "longitude": location["longitude"],
                    "current": (
                        "temperature_2m,apparent_temperature,relative_humidity_2m,"
                        "precipitation,weather_code,wind_speed_10m"
                    ),
                    "timezone": "auto",
                }
            )
        )
        weather = _get_json(forecast_url)
        current = weather.get("current") or {}
        units = weather.get("current_units") or {}
        weather_code = int(current.get("weather_code", -1))
        return {
            "location": {
                "name": location.get("name", city),
                "administrative_area": location.get("admin1", ""),
                "country": location.get("country", ""),
                "latitude": location.get("latitude"),
                "longitude": location.get("longitude"),
                "timezone": weather.get("timezone", ""),
            },
            "observed_at": current.get("time", ""),
            "condition": _WEATHER_CODES.get(weather_code, "unknown"),
            "weather_code": weather_code,
            "temperature": {
                "value": current.get("temperature_2m"),
                "unit": units.get("temperature_2m", "°C"),
            },
            "apparent_temperature": {
                "value": current.get("apparent_temperature"),
                "unit": units.get("apparent_temperature", "°C"),
            },
            "relative_humidity": {
                "value": current.get("relative_humidity_2m"),
                "unit": units.get("relative_humidity_2m", "%"),
            },
            "precipitation": {
                "value": current.get("precipitation"),
                "unit": units.get("precipitation", "mm"),
            },
            "wind_speed": {
                "value": current.get("wind_speed_10m"),
                "unit": units.get("wind_speed_10m", "km/h"),
            },
        }
    except (OSError, ValueError, KeyError, json.JSONDecodeError) as exc:
        return ToolExecutionResult(
            success=False, error_message=f"Weather service request failed: {exc}"
        )


def _load_settings() -> dict:
    """Load settings from SETTINGS_PATH, merged over the defaults.

    A missing file yields the defaults. A corrupt/unreadable file is ignored
    (defaults used) so a bad edit never bricks the app. Only known keys are
    honored; unknown ones are dropped.
    """
    settings = dict(_DEFAULT_SETTINGS)
    try:
        if SETTINGS_PATH.exists():
            with SETTINGS_PATH.open("r", encoding="utf-8") as fh:
                user = json.load(fh)
            if isinstance(user, dict):
                settings.update({k: v for k, v in user.items() if k in settings})
    except (OSError, ValueError):
        # Unreadable or invalid JSON → fall back to defaults silently.
        pass
    return settings


def _save_settings(settings: dict) -> None:
    """Persist settings to SETTINGS_PATH, creating the dir if needed.

    Best-effort: a write failure (e.g. read-only home) is swallowed so the app
    still runs; settings just won't persist.
    """
    try:
        SETTINGS_PATH.parent.mkdir(parents=True, exist_ok=True)
        with SETTINGS_PATH.open("w", encoding="utf-8") as fh:
            json.dump(settings, fh, indent=2, ensure_ascii=False)
    except OSError:
        pass


class AgentEngineWindow(QMainWindow):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("GraphFlow Agent Engine Demo")
        self.resize(760, 640)

        # Manager constructs everything (no initialize()); on a missing native
        # module it raises AgentEngineError — fail fast with a clear message.
        try:
            self.manager = Manager()
            self.manager.register_tool(WEATHER_TOOL, query_weather)
        except AgentEngineError as exc:
            QMessageBox.critical(self, "init failed", str(exc))
            raise

        self.controller = GuiController()

        # Streaming bookkeeping: the current assistant turn streams its
        # ``progress`` events into a single live "[assistant] ..." region that
        # we rewrite in place, then finalize on ``completed`` so the final
        # answer isn't duplicated. ``_stream_anchor`` is the document position
        # at the start of that region; each update selects [anchor, end] and
        # replaces it, which stays correct even when a streamed chunk contains
        # embedded newlines (and thus spans several blocks).
        self._stream_active = False
        self._stream_anchor = -1
        self._option_widgets: list[QCheckBox] = []
        self._option_group: QButtonGroup | None = None

        # Load persisted config (falls back to defaults) and build the UI with
        # the values pre-filled.
        self._settings = _load_settings()
        self._build_ui()
        self._timer = QTimer(self)
        self._timer.setInterval(30)  # ms
        self._timer.timeout.connect(self._on_timer)
        self._timer.start()

    # ---- UI construction ----
    def _build_ui(self) -> None:
        central = QWidget()
        self.setCentralWidget(central)
        root = QVBoxLayout(central)
        s = self._settings

        # Top config bar
        cfg_box = QGroupBox("Configuration")
        cfg_layout = QVBoxLayout(cfg_box)
        row1 = QHBoxLayout()
        self.mode_combo = QComboBox()
        self.mode_combo.addItems(
            ["Fake (offline)", "OpenAI (real)", "Anthropic (real)"])
        self.mode_combo.setCurrentIndex(
            _PROVIDER_TO_INDEX.get(s["provider"], 1))
        row1.addWidget(QLabel("Mode:"))
        row1.addWidget(self.mode_combo, 1)
        row1.addWidget(QLabel("Model:"))
        self.model_edit = QLineEdit(s["model"])
        self.model_edit.setPlaceholderText("deepseek-v4-pro / claude-sonnet-5 / ...")
        row1.addWidget(self.model_edit, 1)
        self.stream_chk = QCheckBox("Stream")
        self.stream_chk.setChecked(bool(s["enable_streaming"]))
        row1.addWidget(self.stream_chk)
        cfg_layout.addLayout(row1)

        row2 = QHBoxLayout()
        row2.addWidget(QLabel("Base URL:"))
        self.base_url_edit = QLineEdit(s["base_url"])
        self.base_url_edit.setPlaceholderText("https://api.openai.com/v1")
        row2.addWidget(self.base_url_edit, 1)
        row2.addWidget(QLabel("API Key:"))
        self.api_key_edit = QLineEdit(s["api_key"])
        self.api_key_edit.setPlaceholderText("sk-... (stored in settings.json)")
        self.api_key_edit.setEchoMode(QLineEdit.Password)
        self.show_key_chk = QCheckBox("Show")
        self.show_key_chk.toggled.connect(self._on_toggle_key_visibility)
        row2.addWidget(self.api_key_edit, 1)
        row2.addWidget(self.show_key_chk)
        cfg_layout.addLayout(row2)

        row3 = QHBoxLayout()
        row3.addWidget(QLabel("Workflow JSON:"))
        self.workflow_edit = QLineEdit(s["workflow"])
        row3.addWidget(self.workflow_edit, 1)
        self.create_btn = QPushButton("Create Agent")
        self.create_btn.clicked.connect(self._on_create)
        self.destroy_btn = QPushButton("Destroy Agent")
        self.destroy_btn.clicked.connect(self._on_destroy)
        self.destroy_btn.setEnabled(False)
        row3.addWidget(self.create_btn)
        row3.addWidget(self.destroy_btn)
        cfg_layout.addLayout(row3)

        row4 = QHBoxLayout()
        row4.addWidget(QLabel("Agent ID:"))
        self.agent_id_label = QLabel("(none)")
        row4.addWidget(self.agent_id_label, 1)
        row4.addWidget(QLabel("State:"))
        self.state_label = QLabel(UiState.IDLE.value)
        row4.addWidget(self.state_label, 1)
        cfg_layout.addLayout(row4)
        root.addWidget(cfg_box)

        # Middle message area
        self.messages = QPlainTextEdit()
        self.messages.setReadOnly(True)
        root.addWidget(self.messages, 3)

        # Question card (hidden until a Question event arrives)
        self.question_box = QGroupBox("Question")
        q_layout = QVBoxLayout(self.question_box)
        self.question_label = QLabel("")
        self.question_label.setWordWrap(True)
        q_layout.addWidget(self.question_label)
        self.options_container = QWidget()
        self.options_layout = QVBoxLayout(self.options_container)
        q_layout.addWidget(self.options_container)
        custom_row = QHBoxLayout()
        custom_row.addWidget(QLabel("Custom answer:"))
        self.custom_edit = QLineEdit()
        custom_row.addWidget(self.custom_edit, 1)
        self.send_answer_btn = QPushButton("Send Answer")
        self.send_answer_btn.clicked.connect(self._on_send_answer)
        custom_row.addWidget(self.send_answer_btn)
        q_layout.addLayout(custom_row)
        self.question_box.setVisible(False)
        root.addWidget(self.question_box)

        # Bottom input
        bottom = QHBoxLayout()
        self.input_edit = QLineEdit()
        self.input_edit.setPlaceholderText("Type a message...")
        self.input_edit.returnPressed.connect(self._on_send)
        bottom.addWidget(self.input_edit, 3)
        self.send_btn = QPushButton("Send")
        self.send_btn.clicked.connect(self._on_send)
        self.cancel_btn = QPushButton("Cancel")
        self.cancel_btn.clicked.connect(self._on_cancel)
        bottom.addWidget(self.send_btn)
        bottom.addWidget(self.cancel_btn)
        root.addLayout(bottom)

        self._refresh_action_state()

    # ---- Settings <-> UI ----
    def _collect_settings(self) -> dict:
        """Read the current config-bar fields into a settings dict."""
        return {
            "provider": _PROVIDERS.get(self.mode_combo.currentIndex(), "fake"),
            "model": self.model_edit.text().strip(),
            "base_url": self.base_url_edit.text().strip(),
            "api_key": self.api_key_edit.text().strip(),
            "workflow": self.workflow_edit.text().strip() or DEFAULT_WORKFLOW,
            "enable_streaming": self.stream_chk.isChecked(),
            # log_level has no UI control; carry the loaded value through.
            "log_level": self._settings.get("log_level", "info"),
        }

    def _persist_settings(self) -> None:
        """Write the current config-bar values back to settings.json."""
        self._settings = self._collect_settings()
        _save_settings(self._settings)

    def _on_toggle_key_visibility(self, visible: bool) -> None:
        self.api_key_edit.setEchoMode(
            QLineEdit.Normal if visible else QLineEdit.Password)

    # ---- Logging helpers ----
    def _log(self, text: str) -> None:
        """Append a finished line and close any in-progress stream line."""
        self._stream_active = False
        self.messages.appendPlainText(text)

    def _stream_replace(self, line: str) -> None:
        """Overwrite the live stream region with ``line``.

        Selects from the recorded stream anchor to the end of document, so the
        whole streamed region is replaced even when a chunk contains embedded
        newlines and spans several blocks (selecting only the last block/visual
        line would leave stale fragments behind).
        """
        cursor = self.messages.textCursor()
        cursor.setPosition(self._stream_anchor)
        cursor.movePosition(QTextCursor.End, QTextCursor.KeepAnchor)
        cursor.removeSelectedText()
        cursor.insertText(line)

    def _stream_update(self, content: str) -> None:
        """Stream assistant text into a single live region (one per turn)."""
        if not content:
            return
        if not self._stream_active:
            # Seed an empty trailing block to host this turn's stream and mark
            # its start as the replacement anchor.
            self.messages.appendPlainText("")
            cursor = self.messages.textCursor()
            cursor.movePosition(QTextCursor.End)
            self._stream_anchor = cursor.position()
            self._stream_active = True
        self._stream_replace(f"[assistant] {content}")

    # ---- Actions ----
    def _on_create(self) -> None:
        provider = _PROVIDERS.get(self.mode_combo.currentIndex(), "fake")
        is_fake = provider == "fake"

        api_key = ""
        if not is_fake:
            # Prefer the key from the config field; fall back to the env var.
            api_key = self.api_key_edit.text().strip()
            if not api_key:
                env_name = (
                    "ANTHROPIC_API_KEY" if provider == "anthropic" else "OPENAI_API_KEY"
                )
                api_key = os.environ.get(env_name, "")
            if not api_key:
                QMessageBox.critical(
                    self, "missing key",
                    f"No API key. Enter it in the API Key field (saved to "
                    f"{SETTINGS_PATH}) or set {env_name}.")
                return

        model = "" if is_fake else self.model_edit.text().strip()
        workflow = self.workflow_edit.text().strip() or DEFAULT_WORKFLOW
        base_url = self.base_url_edit.text().strip()
        streaming = self.stream_chk.isChecked()
        cfg = EngineConfig(
            default_provider=provider,
            llm_model=model,
            workflow_config_file=workflow,
            fake_provider=is_fake,
            enable_streaming=streaming,
        )
        try:
            # create_agent returns the agent_id and raises on failure
            # (MissingApiKeyError / ConfigValidationError / AgentEngineError).
            agent_id = self.manager.create_agent(
                cfg, api_key=api_key, model=model, base_url=base_url)
        except (MissingApiKeyError, ConfigValidationError, AgentEngineError) as exc:
            QMessageBox.critical(self, "create failed", str(exc))
            return

        # Persist the current config so it's remembered next launch.
        self._persist_settings()

        self._stream_active = False
        self.messages.appendPlainText(f"[agent created: {agent_id}]")
        self.controller.on_agent_created(agent_id)
        self._refresh_action_state()

    def _on_destroy(self) -> None:
        if not self.controller.agent_id:
            return
        self.manager.destroy_agent(self.controller.agent_id)
        self._log("[agent destroyed]")
        self.controller.on_agent_destroyed()
        self._refresh_action_state()

    def _on_send(self) -> None:
        text = self.input_edit.text().strip()
        if not text or not self.controller.can_send:
            return
        self._log(f"[you] {text}")
        self.input_edit.clear()
        status = self.manager.submit(self.controller.agent_id, text)
        if status != SubmitStatus.ACCEPTED:
            self._log(f"[submit rejected: {status.value}]")
            return
        self.controller.on_submit_accepted()
        self._refresh_action_state()

    def _on_cancel(self) -> None:
        if not self.controller.can_cancel:
            return
        status = self.manager.cancel(self.controller.agent_id)
        if status != CancelStatus.ACCEPTED:
            self._log(f"[cancel rejected: {status.value}]")
            return
        self.controller.on_cancel_done()
        self._refresh_action_state()

    def _on_send_answer(self) -> None:
        q = self.controller.pending_question
        if q is None:
            return
        # Single-select semantics: read the one checked option (its value, or
        # its label when the value is empty — the fake provider's case).
        selected: list[str] = []
        if self._option_group is not None:
            btn = self._option_group.checkedButton()
            if btn is not None and btn in self._option_widgets:
                idx = self._option_widgets.index(btn)
                if idx < len(q.options):
                    opt = q.options[idx]
                    selected.append(opt.value or opt.label)
        custom = self.custom_edit.text().strip()
        if not selected and not custom:
            return  # nothing to send

        status = self.manager.resume(
            self.controller.agent_id, text=custom, selections=selected)
        if status != ResumeStatus.ACCEPTED:
            self._log(f"[resume rejected: {status.value}]")
            return
        self.custom_edit.clear()
        self.question_box.setVisible(False)
        # A resumed turn streams into a fresh assistant line.
        self._stream_active = False
        self.controller.on_resume_accepted()
        self._refresh_action_state()

    # ---- Timer-driven event pump ----
    def _on_timer(self) -> None:
        for ev in self.manager.poll_events():
            self.controller.handle_event(ev)
            t = ev.type
            if t == EventType.COMPLETED.value:
                content = ev.content or ""
                if self._stream_active:
                    # Finalize the live stream line with the canonical answer.
                    self._stream_replace(f"[assistant] {content}")
                    self._stream_active = False
                elif content:
                    self._log(f"[assistant] {content}")
            elif t == EventType.FAILED.value:
                self._log(f"[error] {ev.error_message or ev.error_code}")
            elif t == EventType.QUESTION.value:
                self._show_question_card()
            elif t == EventType.PERMISSION.value:
                self._show_question_card()
            elif t == EventType.PROGRESS.value:
                # Live streaming: rewrite the single assistant line in place.
                self._stream_update(ev.content)
            elif t == EventType.TOOL_START.value:
                name = ev.tool_call.name if ev.tool_call else ""
                self._log(f"[tool start] {name}" if name else "[tool start]")
            elif t == EventType.TOOL_END.value:
                name = ev.tool_call.name if ev.tool_call else ""
                self._log(f"[tool end] {name}" if name else "[tool end]")
            elif t == EventType.CANCELLED.value:
                self._log("[cancelled]")
            # created / started / destroyed / cancel_requested → controller-only.
        self._refresh_action_state()

    def _show_question_card(self) -> None:
        q = self.controller.pending_question
        if q is None:
            self.question_box.setVisible(False)
            return
        self.question_box.setTitle(
            "Tool Permission" if q.kind == "permission" else "Question"
        )
        self.question_label.setText(f"[{q.header}] {q.question}")
        # Clear old option widgets.
        for i in reversed(range(self.options_layout.count())):
            w = self.options_layout.takeAt(i).widget()
            if w is not None:
                w.deleteLater()
        self._option_widgets = []
        # Fresh exclusive group → single-select checkboxes.
        self._option_group = QButtonGroup(self)
        self._option_group.setExclusive(True)
        for opt in q.options:
            label = f"{opt.label}  —  {opt.description}" if opt.description else opt.label
            chk = QCheckBox(label)
            self._option_widgets.append(chk)
            self._option_group.addButton(chk)
            self.options_layout.addWidget(chk)
        self.question_box.setVisible(True)

    # ---- State reflection ----
    def _refresh_action_state(self) -> None:
        c = self.controller
        self.create_btn.setEnabled(not c.agent_id)
        self.destroy_btn.setEnabled(bool(c.agent_id))
        self.send_btn.setEnabled(c.can_send)
        self.cancel_btn.setEnabled(c.can_cancel)
        self.input_edit.setEnabled(c.can_send)
        self.agent_id_label.setText(c.agent_id or "(none)")
        self.state_label.setText(c.state.value)

    # ---- Shutdown ----
    def closeEvent(self, event) -> None:  # noqa: N802 (Qt API)
        # Persist any config-bar edits before quitting.
        try:
            self._persist_settings()
        except Exception:
            pass
        try:
            self._timer.stop()
        except Exception:
            pass
        try:
            self.manager.stop()
        except Exception:
            pass
        super().closeEvent(event)


def main() -> int:
    # Log level: env var overrides the value in settings.json (which itself
    # defaults to "info"). No-op until initialize_logging() is called.
    settings = _load_settings()
    level = os.environ.get("GRAPHFLOW_LOG_LEVEL") or settings.get("log_level", "info")
    initialize_logging(level)
    app = QApplication(sys.argv)
    try:
        win = AgentEngineWindow()
    except AgentEngineError:
        return 1  # init failure already shown via QMessageBox in __init__.
    win.show()
    return app.exec()


if __name__ == "__main__":
    sys.exit(main())
