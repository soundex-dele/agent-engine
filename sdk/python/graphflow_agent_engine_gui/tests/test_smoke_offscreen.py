"""Offscreen GUI smoke for graphflow_agent_engine_gui.

Constructs the PySide6 window under ``QT_QPA_PLATFORM=offscreen``, creates a
fake agent, submits one turn, auto-answers the mid-turn question (first
option, mirroring ``conftest.first_option_responder``), and advances the Qt
event loop until the turn reaches a terminal state — asserting no crash and
that an assistant message was produced.

Requires the built ``_agent_engine_native`` extension (the fake provider runs
fully offline; no API key, no network).
"""

from __future__ import annotations

import sys
import time


def test_window_full_fake_turn_no_crash():
    from PySide6.QtTest import QTest
    from PySide6.QtWidgets import QApplication

    import agent_engine_gui as gui
    from graphflow_agent_engine_gui.controller import UiState

    app = QApplication.instance() or QApplication(sys.argv)
    win = gui.AgentEngineWindow()
    win.show()
    try:
        # Settings are persisted across local runs; force Fake (offline) so
        # this smoke test never depends on the developer's last GUI mode.
        win.mode_combo.setCurrentIndex(0)

        win._on_create()
        assert win.controller.agent_id, "fake agent was not created"
        assert win.controller.state == UiState.IDLE

        win.input_edit.setText("Hello from the offscreen smoke test.")
        win._on_send()
        assert win.controller.state == UiState.RUNNING

        answered = False
        completed = False
        deadline = time.time() + 20  # the fake turn completes in well under 1s
        while time.time() < deadline:
            # qWait processes events for ~40 ms, letting the 30 ms QTimer fire
            # and drain the native event queue on the main thread.
            QTest.qWait(40)

            if not answered and win.controller.state == UiState.WAITING_FOR_USER:
                # Auto-select the first option (single-select checkbox group).
                if win._option_widgets:
                    win._option_widgets[0].setChecked(True)
                win._on_send_answer()
                answered = True
                continue

            if (answered
                    and win.controller.state == UiState.IDLE
                    and win.controller.last_response):
                completed = True
                break

        assert answered, "the fake turn never asked its mid-turn question"
        assert completed, "the fake turn did not reach a terminal completed state"

        text = win.messages.toPlainText()
        assert "[assistant]" in text, (
            "expected an [assistant] line after completion; log was:\n" + text)
    finally:
        win.close()  # triggers closeEvent → timer.stop + manager.stop
        app.processEvents()
