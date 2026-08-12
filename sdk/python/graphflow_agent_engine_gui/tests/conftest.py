"""Shared bootstrap for the graphflow_agent_engine_gui test suite.

Inserts ``sdk/python`` (so ``graphflow_agent_engine`` and
``graphflow_agent_engine_gui`` import) and ``sdk/python/examples`` (so the
offscreen smoke test can ``import agent_engine_gui``) onto ``sys.path`` when
pytest runs from anywhere in the repo. Mirrors the pattern used by
``graphflow_agent_engine/tests/conftest.py``.
"""

from __future__ import annotations

import os
import sys
from pathlib import Path

_PKG_PARENT = Path(__file__).resolve().parents[2]  # .../sdk/python
_EXAMPLES = _PKG_PARENT / "examples"
for _p in (str(_PKG_PARENT), str(_EXAMPLES)):
    if _p not in sys.path:
        sys.path.insert(0, _p)

# Default the Qt platform to offscreen so the smoke test never needs a display.
os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
