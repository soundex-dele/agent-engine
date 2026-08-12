"""End-to-end agent-engine workflow: strip punctuation, validate, self-heal.

A scripted, non-GUI companion to ``agent_engine_gui.py``. It exercises the
sync :class:`graphflow_agent_engine.Engine` in a realistic multi-step pipeline:

1. **Pre-fabricate text** — Python writes a punctuation-heavy bilingual
   paragraph to ``input.txt`` (this is the "预制一段文字" step; done locally,
   no AI involved).
2. **AI strips punctuation + writes a new file** — one ``engine.query()`` turn
   asks the agent to read ``input.txt``, remove every punctuation mark, and
   write the cleaned text to ``output.txt``.
3. **AI emits JSON** — the agent's final answer must be a JSON object (per a
   schema baked into the system prompt) describing what it did.
4. **Parse + verify + self-correct** — the script parses that JSON itself,
   reads ``output.txt`` back, and independently checks (a) the JSON is
   well-formed and schema-complete, (b) the output file exists, and (c) it
   contains *zero* residual punctuation (detected via Unicode category, so it
   works for both Chinese and English). If anything fails, the script sends a
   *correction* query to the **same** agent (which still holds the prior turn's
   context) describing the exact problem, and retries up to ``--max-retries``
   times.

Credentials reuse ``~/.graphflow/settings.json`` (the same file the GUI reads /
writes), so once you've configured the GUI this script runs unchanged. CLI
flags / env vars override any setting.

Run (from anywhere):
    python sdk/python/examples/remove_punctuation_workflow.py
    python sdk/python/examples/remove_punctuation_workflow.py --max-retries 4
    python sdk/python/examples/remove_punctuation_workflow.py --provider fake   # offline; won't really clean text

Exit code: 0 on a fully validated result, non-zero if it never converges.
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import unicodedata
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

# Allow running directly: `python examples/remove_punctuation_workflow.py`
# without installing the package. ``graphflow_agent_engine`` lives in
# sdk/python, one level above this examples/ directory.
_SDK_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _SDK_DIR not in sys.path:
    sys.path.insert(0, _SDK_DIR)

from graphflow_agent_engine import (  # noqa: E402
    AgentEngineError,
    Engine,
    EngineConfig,
    MissingApiKeyError,
    QueryResult,
    QueryStatus,
    SDKMessage,
    initialize_logging,
)

# ---------------------------------------------------------------------------
# Paths & constants
# ---------------------------------------------------------------------------

# User-local settings file — same location the GUI uses, so credentials
# configured there are reused here. C:\\Users\\<user>\\.graphflow\\settings.json
SETTINGS_PATH = Path.home() / ".graphflow" / "settings.json"

# Default workflow topology shipped with the engine.
REPO_ROOT = Path(__file__).resolve().parents[3]
DEFAULT_WORKFLOW = str(
    REPO_ROOT / "examples" / "agent_workflow.json"
)

# Scratch directory for this example's input/output files. Kept under examples/
# so everything is self-contained and easy to inspect.
DATA_DIR = Path(__file__).resolve().parent / "_data" / "remove_punctuation"
INPUT_FILE = DATA_DIR / "input.txt"
OUTPUT_FILE = DATA_DIR / "output.txt"

# Defaults used when settings.json is absent or a key is missing. The API key
# is intentionally blank — set it via the GUI, settings.json, or env var.
_DEFAULT_SETTINGS: Dict[str, Any] = {
    "provider": "openai",
    "model": "deepseek-v4-pro",
    "base_url": "https://api.deepseek.com/v1",
    "api_key": "",
    "workflow": DEFAULT_WORKFLOW,
    "enable_streaming": False,
    "log_level": "warning",
}

MAX_RETRIES_DEFAULT = 3

# The punctuation-heavy paragraph written to input.txt. Mixes Chinese and
# English with assorted punctuation (full-width & ASCII) so there's something
# non-trivial for the agent to strip.
SAMPLE_TEXT = (
    "Hello, 世界！这是一个测试段落——它包含很多标点符号。\n"
    "Can you believe it? Yes, really: the quick, brown fox "
    "(which was, admittedly, quite tired) jumped over the lazy dog...\n"
    "“引号”、“顿号”、省略号……以及破折号——都应被移除；"
    "数字 123、字母 ABC、以及汉字本身应当保留！对吧？\n"
)


# ---------------------------------------------------------------------------
# Settings (mirror agent_engine_gui.py's loader, trimmed)
# ---------------------------------------------------------------------------

def load_settings() -> Dict[str, Any]:
    """Load ``~/.graphflow/settings.json`` merged over defaults.

    A missing file yields the defaults; a corrupt file is ignored so a bad
    edit never bricks the script. Only known keys are honored.
    """
    settings = dict(_DEFAULT_SETTINGS)
    try:
        if SETTINGS_PATH.exists():
            with SETTINGS_PATH.open("r", encoding="utf-8") as fh:
                user = json.load(fh)
            if isinstance(user, dict):
                settings.update({k: v for k, v in user.items() if k in settings})
    except (OSError, ValueError):
        pass
    return settings


# ---------------------------------------------------------------------------
# Punctuation detection (the script's independent ground truth)
# ---------------------------------------------------------------------------

def is_punctuation(ch: str) -> bool:
    """True for any Unicode punctuation mark.

    Uses the general category (``P*``) so both ASCII punctuation (``.,!?``)
    and CJK full-width punctuation (``，。！“”……``) are caught uniformly,
    without maintaining a hand-written character set.
    """
    # unicodedata.category returns e.g. 'Po' (punctuation, other),
    # 'Pi'/'Pf' (initial/final quote), 'Ps'/'Pe' (open/close), 'Pc'/'Pd'/'Pm'.
    return unicodedata.category(ch).startswith("P")


def count_punctuation(text: str) -> int:
    return sum(1 for ch in text if is_punctuation(ch))


def find_punctuation_samples(text: str, limit: int = 5) -> List[str]:
    """Return up to ``limit`` distinct leftover punctuation chars (for error
    messages)."""
    seen: List[str] = []
    for ch in text:
        if is_punctuation(ch) and ch not in seen:
            seen.append(ch)
        if len(seen) >= limit:
            break
    return seen


# ---------------------------------------------------------------------------
# JSON extraction from an LLM answer
# ---------------------------------------------------------------------------

def extract_json_object(text: str) -> Optional[Dict[str, Any]]:
    """Pull the first balanced ``{...}`` object out of ``text``.

    LLMs often wrap JSON in ```json fences or surround it with prose even when
    told not to. This scans for the first ``{`` and tracks brace depth while
    respecting string literals (so braces inside strings don't fool the
    counter), then ``json.loads`` the slice.
    """
    if not text:
        return None
    start = text.find("{")
    if start == -1:
        return None

    depth = 0
    in_string = False
    escape = False
    for i in range(start, len(text)):
        ch = text[i]
        if in_string:
            if escape:
                escape = False
            elif ch == "\\":
                escape = True
            elif ch == '"':
                in_string = False
            continue
        if ch == '"':
            in_string = True
        elif ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                candidate = text[start : i + 1]
                try:
                    parsed = json.loads(candidate)
                except json.JSONDecodeError:
                    return None
                return parsed if isinstance(parsed, dict) else None
    return None


# ---------------------------------------------------------------------------
# Validation — the script's independent check of the AI's work
# ---------------------------------------------------------------------------

# Required JSON keys and their expected JSON types.
_REQUIRED_FIELDS: Dict[str, type] = {
    "status": str,
    "source_file": str,
    "output_file": str,
    "original_char_count": int,
    "cleaned_char_count": int,
    "punctuation_removed": int,
}


def validate_result(
    answer: str, expected_output: Path
) -> Tuple[Optional[Dict[str, Any]], List[str]]:
    """Validate the agent's JSON answer against the on-disk output file.

    Returns ``(parsed_json_or_None, errors)``. ``errors`` is empty iff the
    result is fully acceptable. Each error is a concrete, AI-actionable
    sentence (fed back as a correction prompt).
    """
    errors: List[str] = []

    data = extract_json_object(answer)
    if data is None:
        return None, [
            "你的回答不是合法的 JSON 对象。请只返回一个符合 schema 的 JSON "
            "对象，不要附加任何说明文字或 markdown 代码围栏。"
        ]

    # --- schema completeness / types ---
    for key, typ in _REQUIRED_FIELDS.items():
        if key not in data:
            errors.append(f"JSON 缺少必需字段 '{key}'。")
        elif not isinstance(data[key], typ):
            # bool is a subclass of int; reject it for count fields.
            if isinstance(data[key], bool) and typ is int:
                errors.append(f"字段 '{key}' 应为整数，而不是布尔值。")
            else:
                errors.append(
                    f"字段 '{key}' 的类型应为 {typ.__name__}，"
                    f"实际为 {type(data[key]).__name__}。"
                )
    if errors:
        # Don't proceed to file checks if the JSON itself is malformed.
        return data, errors

    # --- output file must exist & match the declared path ---
    declared_output = str(data.get("output_file", "")).strip()
    if not declared_output:
        errors.append("字段 'output_file' 为空；请提供输出文件的绝对路径。")
        return data, errors

    # Resolve whatever the AI returned against our expected location: accept an
    # exact match, or a bare filename, or an absolute path pointing here.
    resolved = _resolve_output_path(declared_output, expected_output)
    if resolved is None:
        errors.append(
            f"'output_file' 声明为 '{declared_output}'，但应为 "
            f"'{expected_output}'（或仅文件名 '{expected_output.name}'）。"
        )
        return data, errors

    if not resolved.exists():
        errors.append(f"输出文件不存在：{resolved}。请用 Write 工具创建它。")
        return data, errors

    content = resolved.read_text(encoding="utf-8")

    # --- the real deliverable: zero residual punctuation ---
    leftover = count_punctuation(content)
    if leftover > 0:
        samples = "".join(find_punctuation_samples(content))
        errors.append(
            f"输出文件中仍残留 {leftover} 个标点符号（例如：{samples}）。"
            "请重新生成，确保输出不含任何标点。"
        )

    # --- cross-check the reported cleaned_char_count vs. reality ---
    actual_cleaned = len(content)
    declared_cleaned = int(data["cleaned_char_count"])
    if declared_cleaned != actual_cleaned:
        errors.append(
            f"'cleaned_char_count' 声明为 {declared_cleaned}，"
            f"但输出文件实际有 {actual_cleaned} 个字符。请修正该字段"
            "（或确保文件内容与计数一致）。"
        )

    # --- punctuation_removed should be non-negative & internally consistent ---
    removed = int(data["punctuation_removed"])
    original = int(data["original_char_count"])
    if removed < 0:
        errors.append("'punctuation_removed' 不能为负数。")
    elif original - removed != declared_cleaned:
        # original_char_count − punctuation_removed should equal cleaned_char_count.
        errors.append(
            f"计数不一致：original_char_count({original}) − "
            f"punctuation_removed({removed}) ≠ cleaned_char_count"
            f"({declared_cleaned})。请核对三个字段的数值。"
        )

    return data, errors


def _resolve_output_path(declared: str, expected: Path) -> Optional[Path]:
    """Map the AI-declared output path onto our expected file, tolerating
    absolute paths, bare filenames, or forward/back slashes."""
    declared_path = Path(declared)
    # Exact or absolute match.
    if declared_path == expected or declared_path.resolve() == expected.resolve():
        return expected
    # Bare filename match.
    if declared_path.name == expected.name and (
        declared_path.parent == Path() or declared_path.parent == expected.parent
    ):
        return expected
    # An absolute path whose name matches and lives under our data dir.
    if declared_path.is_absolute() and declared_path.name == expected.name:
        try:
            resolved = declared_path.resolve()
            if resolved == expected.resolve():
                return expected
        except OSError:
            pass
    return None


# ---------------------------------------------------------------------------
# Step 1: pre-fabricate the input text
# ---------------------------------------------------------------------------

def prepare_input_file() -> Tuple[str, int]:
    """Write the canned paragraph to INPUT_FILE. Returns (text, punct_count)."""
    DATA_DIR.mkdir(parents=True, exist_ok=True)
    INPUT_FILE.write_text(SAMPLE_TEXT, encoding="utf-8")
    return SAMPLE_TEXT, count_punctuation(SAMPLE_TEXT)


# ---------------------------------------------------------------------------
# Step 2-3: build the engine & the prompts
# ---------------------------------------------------------------------------

SYSTEM_PROMPT = """\
你是一个文本处理助手，可以调用 Read / Write 等文件工具。

你的职责：读取指定的输入文件，去除其中**所有标点符号**，把结果写入指定的输出\
文件，并返回一段 JSON 描述处理结果。

“标点符号”包括但不限于：中英文的逗号、句号、感叹号、问号、分号、冒号、引号\
（含中英文引号 “”‘’ "" ''）、括号（含全角（）与半角 ()）、破折号、省略号、\
顿号、书名号等。简言之：Unicode “标点 (Punctuation)” 类别的任何字符都要移除。\
数字、字母、汉字、空格、换行 均应原样保留。

返回的 JSON 必须严格符合以下 schema，且**只返回 JSON 对象本身**，不要 markdown \
代码围栏、不要任何解释：
{
  "status": "success" 或 "failed",
  "source_file": "<输入文件的绝对路径>",
  "output_file": "<输出文件的绝对路径>",
  "original_char_count": <整数，输入文件的字符数>,
  "cleaned_char_count": <整数，输出文件的字符数>,
  "punctuation_removed": <整数，被移除的标点数量>,
  "preview": "<输出文件前 80 个字符的预览>"
}
"""


def first_task_prompt(input_file: Path, output_file: Path) -> str:
    return (
        f"请处理输入文件：{input_file}\n"
        f"1) 用 Read 读取它的内容；\n"
        f"2) 去除其中所有标点符号；\n"
        f"3) 用 Write 把去标点后的结果写入：{output_file}\n"
        f"4) 返回符合 schema 的 JSON（只返回 JSON 本身）。"
    )


def correction_prompt(errors: List[str]) -> str:
    bullets = "\n".join(f"  - {e}" for e in errors)
    return (
        "你上一次返回的结果未通过脚本校验，原因如下：\n"
        f"{bullets}\n\n"
        "请修正这些问题：必要时重新读写文件，然后**只**返回一份合法的 JSON。"
    )


def build_engine(settings: Dict[str, Any]) -> Engine:
    """Construct a sync Engine from the merged settings."""
    provider = str(settings["provider"]).lower()
    is_fake = provider == "fake"
    api_key = str(settings.get("api_key", ""))

    if not is_fake and not api_key:
        env_name = (
            "ANTHROPIC_API_KEY" if provider == "anthropic" else "OPENAI_API_KEY"
        )
        raise MissingApiKeyError(
            f"未配置 API key。请在 {SETTINGS_PATH} 中设置 api_key，"
            f"或设置环境变量 {env_name}，或使用 --provider fake 离线运行。"
        )

    config = EngineConfig(
        default_provider=provider,
        llm_model="" if is_fake else str(settings.get("model", "")),
        llm_base_url=str(settings.get("base_url", "")),
        workflow_config_file=str(settings.get("workflow", DEFAULT_WORKFLOW)),
        fake_provider=is_fake,
        enable_streaming=bool(settings.get("enable_streaming", False)),
        enable_permissions=False,  # auto-allow tools (matches the GUI)
        working_directory=str(DATA_DIR),
        system_prompt=SYSTEM_PROMPT,
    )
    return Engine(
        config,
        api_key=api_key,
        base_url=str(settings.get("base_url", "")),
        model="" if is_fake else str(settings.get("model", "")),
    )


# ---------------------------------------------------------------------------
# Streaming callback (observability)
# ---------------------------------------------------------------------------

def make_message_printer(verbose: bool):
    """Return an on_message callback that prints tool/progress events so the
    workflow is observable as it runs."""

    def _print(msg: SDKMessage) -> None:
        if not verbose:
            # Always show tool calls even when quiet — they're the interesting bit.
            if msg.type not in ("tool_use", "tool_result"):
                return
        if msg.type == "tool_use":
            preview = (msg.content or "")[:120]
            print(f"    [tool] {msg.tool_name}: {preview}")
        elif msg.type == "tool_result":
            tag = "ERROR" if msg.is_error else "ok"
            preview = (msg.content or "")[:120]
            print(f"    [tool {tag}] {preview}")
        elif msg.type == "progress":
            if msg.content:
                print(f"    [{msg.subtype or 'progress'}] {msg.content[:120]}")

    return _print


# ---------------------------------------------------------------------------
# Orchestration
# ---------------------------------------------------------------------------

def run_once(engine: Engine, prompt: str) -> str:
    """Submit ``prompt`` and return the assistant's final answer text.

    Raises AgentEngineError on transport failures; a FAILED/CANCELLED terminal
    status is surfaced as a RuntimeError carrying the engine's error message.
    """
    result: QueryResult = engine.query(prompt)
    if result.status == QueryStatus.COMPLETED:
        return result.final_answer
    raise RuntimeError(
        f"查询未完成：status={result.status.value}, "
        f"error={result.error_message or '(none)'}"
    )


def run(args: argparse.Namespace) -> int:
    settings = load_settings()

    # CLI / env overrides.
    if args.provider:
        settings["provider"] = args.provider
    if args.model:
        settings["model"] = args.model
    if args.base_url:
        settings["base_url"] = args.base_url
    if args.api_key:
        settings["api_key"] = args.api_key
    if args.workflow:
        settings["workflow"] = args.workflow
    if args.log_level:
        settings["log_level"] = args.log_level

    level = os.environ.get("GRAPHFLOW_LOG_LEVEL") or str(
        settings.get("log_level", "warning")
    )
    try:
        initialize_logging(level)
    except Exception as exc:  # pragma: no cover - defensive
        print(f"[warn] initialize_logging 失败：{exc}", file=sys.stderr)

    is_fake = str(settings["provider"]).lower() == "fake"
    print("=" * 72)
    print("GraphFlow Agent Engine — 去标点工作流")
    print("=" * 72)
    print(f"provider : {settings['provider']}"
          f"{' (offline, 无法真正清理文本)' if is_fake else ''}")
    print(f"model    : {settings.get('model') or '(fake)'}")
    print(f"base_url : {settings.get('base_url') or '(default)'}")
    print(f"data dir : {DATA_DIR}")
    print(f"retries  : up to {args.max_retries}")
    print("-" * 72)

    # --- Step 1: pre-fabricate the input text ---
    text, punct_count = prepare_input_file()
    print(f"[1/4] 已预制输入文本 → {INPUT_FILE}")
    print(f"      字符数={len(text)}，其中标点 {punct_count} 个")
    # Start each run with a clean output file so validation isn't fooled by a
    # stale previous run.
    if OUTPUT_FILE.exists():
        OUTPUT_FILE.unlink()

    # --- Step 2-3: build engine & ask the agent to do the work ---
    try:
        engine = build_engine(settings)
    except (MissingApiKeyError, AgentEngineError) as exc:
        print(f"[error] 无法创建引擎：{exc}", file=sys.stderr)
        return 2

    engine.on_message(make_message_printer(args.verbose))

    try:
        prompt = first_task_prompt(INPUT_FILE, OUTPUT_FILE)
        attempt = 0
        data: Optional[Dict[str, Any]] = None
        errors: List[str] = []

        while attempt <= args.max_retries:
            label = "首次" if attempt == 0 else f"修正 #{attempt}"
            print(f"\n[2/4] 提交任务给 AI（{label}）…")
            answer = run_once(engine, prompt)
            print(f"[3/4] AI 返回（前 200 字）：{answer[:200]!r}")

            data, errors = validate_result(answer, OUTPUT_FILE)
            if not errors:
                print(f"\n[4/4] ✅ 校验通过（{label}）。")
                break

            print(f"[4/4] ❌ 校验失败（{label}），共 {len(errors)} 处：")
            for e in errors:
                print(f"      - {e}")

            if attempt == args.max_retries:
                break  # out of retries
            prompt = correction_prompt(errors)
            attempt += 1
    finally:
        engine.close()

    # --- Outcome ---
    print("\n" + "=" * 72)
    if data is not None and not errors:
        print("✅ 工作流成功完成。AI 返回的 JSON：")
        print(json.dumps(data, ensure_ascii=False, indent=2))
        print(f"\n清洗后的文件：{OUTPUT_FILE}")
        print("文件内容预览：")
        print(OUTPUT_FILE.read_text(encoding="utf-8")[:400])
        return 0

    print("❌ 工作流未能在限定次数内通过校验。最后的问题：")
    for e in errors:
        print(f"    - {e}")
    if data is not None:
        print("\n最后一次 AI 返回的 JSON（可能不合法）：")
        print(json.dumps(data, ensure_ascii=False, indent=2))
    return 1


def parse_args(argv: Optional[List[str]] = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="用 graphflow_agent_engine 去除文本标点、写新文件、"
        "返回 JSON 并自校验/自修正的工作流示例。",
    )
    p.add_argument("--provider", default=None,
                   help="覆盖 provider（fake / openai / anthropic）")
    p.add_argument("--model", default=None, help="覆盖 model")
    p.add_argument("--base-url", default=None, help="覆盖 LLM base_url")
    p.add_argument("--api-key", default=None, help="覆盖 API key")
    p.add_argument("--workflow", default=None, help="覆盖 workflow JSON 路径")
    p.add_argument("--log-level", default=None,
                   help="覆盖 C++ 日志级别（trace/debug/info/warn/error）")
    p.add_argument("--max-retries", type=int, default=MAX_RETRIES_DEFAULT,
                   help=f"校验失败后的最大修正次数（默认 {MAX_RETRIES_DEFAULT}）")
    p.add_argument("-v", "--verbose", action="store_true",
                   help="打印 progress 事件（默认只打印工具调用）")
    return p.parse_args(argv)


if __name__ == "__main__":
    sys.exit(run(parse_args()))
