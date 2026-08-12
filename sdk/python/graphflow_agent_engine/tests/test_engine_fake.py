"""End-to-end tests for the sync ``Engine`` against the offline fake provider.

These exercise Engine → Manager → _agent_engine_native → agent_engine_api →
AgentEngine, including streaming progress, the mid-turn question→resume path,
message-log accumulation, and clear (agent recreate).

Run from ``sdk/python``:  ``python -m pytest graphflow_agent_engine/tests``
(requires the built ``_agent_engine_native`` .pyd).
"""

from __future__ import annotations

import pytest

from graphflow_agent_engine import Engine, QueryStatus, SDKMessage


def _answer_first(question, respond) -> None:
    """on_question callback: auto-select the first option (mirror the smokes)."""
    from graphflow_agent_engine import QuestionAnswer

    options = getattr(question, "options", []) or []
    if options:
        first = options[0]
        sel = getattr(first, "value", "") or getattr(first, "label", "")
        respond(QuestionAnswer(selections=[sel]))
    else:
        respond(QuestionAnswer(is_custom=True, custom_text="yes"))


def test_query_completes(fake_config) -> None:
    with Engine(fake_config) as engine:
        engine.on_question(_answer_first)
        result = engine.query("Hello from the pytest suite.")

    assert result.status == QueryStatus.COMPLETED
    assert result.final_answer
    assert result.success


def test_streaming_on_message(fake_config) -> None:
    received: list[SDKMessage] = []
    with Engine(fake_config) as engine:
        engine.on_question(_answer_first)
        engine.on_message(lambda msg: received.append(msg))
        engine.query("Stream some progress please.")

    # The fake provider emits ≥1 progress/thinking/tool message before completing.
    assert len(received) >= 1
    assert any(msg.type for msg in received)


def test_question_callback_invoked(fake_config) -> None:
    called = {"n": 0}

    def on_question(question, respond):
        called["n"] += 1
        _answer_first(question, respond)

    with Engine(fake_config) as engine:
        engine.on_question(on_question)
        engine.query("Ask me a question mid-turn.")

    # The fake provider pauses with AskUserQuestion, so the callback must fire.
    assert called["n"] >= 1


def test_get_and_clear_messages(fake_config) -> None:
    with Engine(fake_config) as engine:
        engine.on_question(_answer_first)
        engine.query("Tell me something.")
        assert len(engine.get_messages()) >= 1

        engine.clear_messages()
        assert engine.get_messages() == []

        # After recreate the agent still answers (fresh history, same config).
        result = engine.query("One more thing.")
        assert result.status == QueryStatus.COMPLETED


def test_query_preloads_skill_through_tool_flow(fake_config) -> None:
    received: list[SDKMessage] = []
    with Engine(fake_config) as engine:
        engine.on_question(_answer_first)
        engine.on_message(received.append)
        result = engine.query(
            "Use the selected skill.",
            system_prompt="You are an updated agent.",
            preload_skills=["verify"],
        )

    assert result.status == QueryStatus.COMPLETED
    assert any(
        message.type == "tool_use" and message.tool_name == "Skill"
        for message in received
    )
    assert any(
        message.type == "tool_result" and "# Skill: verify" in message.content
        for message in received
    )
    assert any(
        message.type == "progress" and message.subtype == "skill"
        for message in received
    )
