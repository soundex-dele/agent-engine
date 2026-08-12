"""Native module loader for ``_agent_engine_native`` (the pybind11 binding).

Searches the package directory and its ``Debug`` / ``Release`` / ``.``
subdirectories for the compiled extension, mirroring the sibling
``claw_agent_engine`` loader. The native module does not exist yet — this
loader is written up-front so ``manager.py`` / ``engine.py`` can call
``load_native()`` unchanged once the binding lands.
"""

from __future__ import annotations

import importlib
import sys
from pathlib import Path
from types import ModuleType

from .exceptions import AgentEngineError

_NATIVE_MODULE_NAME = "_agent_engine_native"


def load_native() -> ModuleType:
    """Import the ``_agent_engine_native`` pybind11 module.

    Order:
      1. Plain ``from . import _agent_engine_native`` (works when the ``.pyd``
         is installed next to this file, e.g. after ``pip install -e .``).
      2. Search ``Debug`` / ``Release`` / ``.`` subdirectories of the package
         (development layout produced by CMake), prepending each to
         ``sys.path`` on success.
      3. Raise :class:`AgentEngineError` with a helpful message.
    """
    # 1. Direct import (installed / in-tree next to this file).
    try:
        from . import _agent_engine_native  # type: ignore
        return _agent_engine_native
    except ImportError:
        pass

    # 2. Development layout: <pkg>/Debug|Release|./_agent_engine_native.pyd
    pkg_dir = Path(__file__).parent
    for subdir in ("Debug", "Release", "."):
        candidate = pkg_dir / subdir
        if candidate.is_dir():
            sys.path.insert(0, str(candidate))
            try:
                mod = importlib.import_module(_NATIVE_MODULE_NAME)
                return mod
            except ImportError:
                sys.path.pop(0)
                continue

    # 3. Not found.
    raise AgentEngineError(
        f"Cannot find the {_NATIVE_MODULE_NAME} module. "
        "The C++ pybind11 binding has not been built yet. "
        "Build the SDK with GRAPHFLOW_BUILD_PYTHON_SDK=ON (produces "
        f"{_NATIVE_MODULE_NAME}.pyd under graphflow_agent_engine/Debug or "
        "/Release), or `pip install -e .` from sdk/python/."
    )
