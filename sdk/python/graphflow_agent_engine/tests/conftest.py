"""Shared fixtures for the graphflow_agent_engine test suite.

The fake provider runs fully offline (no network, no API key) and drives the
same node graph as the real providers, so these tests exercise the whole
Engine → Manager → native → facade → AgentEngine stack end to end.
"""

from __future__ import annotations

import sys
from pathlib import Path

# Ensure the package (sdk/python/) is importable when running pytest from
# anywhere in the repo.
PKG_PARENT = Path(__file__).resolve().parents[2]  # .../sdk/python
if str(PKG_PARENT) not in sys.path:
    sys.path.insert(0, str(PKG_PARENT))

REPO_ROOT = Path(__file__).resolve().parents[4]  # .../agent-engine
WORKFLOW_JSON = REPO_ROOT / "examples" / "agent_workflow.json"

import pytest  # noqa: E402


@pytest.fixture
def workflow_config_file() -> str:
    return str(WORKFLOW_JSON)


@pytest.fixture
def fake_config(workflow_config_file):
    from graphflow_agent_engine import EngineConfig

    return EngineConfig(
        fake_provider=True,
        default_provider="fake",
        workflow_config_file=workflow_config_file,
        enable_streaming=True,
    )


def first_option_responder():
    """Return an on_question callback that auto-selects the first option.

    Mirrors the C++/M2 smoke: respond with the option's value (falling back to
    its label) so the fake provider's mid-turn AskUserQuestion unblocks and the
    turn reaches a terminal Completed event.
    """

    def on_question(question, respond):
        from graphflow_agent_engine import QuestionAnswer

        options = getattr(question, "options", []) or []
        if options:
            first = options[0]
            sel = getattr(first, "value", "") or getattr(first, "label", "")
            respond(QuestionAnswer(selections=[sel]))
        else:
            respond(QuestionAnswer(is_custom=True, custom_text="yes"))

    return on_question
