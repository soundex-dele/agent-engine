"""Pure-Python GUI state controller package for ``graphflow_agent_engine``.

This package is intentionally Qt-free: only :mod:`controller` (a small state
machine over our :class:`~graphflow_agent_engine.types.Event` stream) lives
here, so it can be unit-tested without a display. The PySide6 window lives in
``sdk/python/examples/agent_engine_gui.py`` and depends on this package, not
the other way around — PySide6 is an optional dependency of the GUI only.
"""

from __future__ import annotations

from .controller import GuiController, PendingQuestion, UiState

__all__ = ["GuiController", "PendingQuestion", "UiState"]
