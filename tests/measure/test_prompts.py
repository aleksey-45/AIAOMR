"""Prompt 契约：稳定前缀、必备条款、版本注册表（规格 §4.2、V-03、V-11、AD-06/07）。"""

from __future__ import annotations

from pathlib import Path

from aiaomr.measure import prompt_registry
from aiaomr.measure.correction import load_prompt as load_correction_prompt
from aiaomr.measure.global_facts import load_header_prompt, load_keysig_prompt
from aiaomr.measure.read import load_prompt as load_system_prompt
from aiaomr.measure.rhythm_review import load_review_prompt
from aiaomr.measure.route import load_prompt as load_route_prompt
from aiaomr.measure.structure import load_prompt as load_structure_prompt

PROMPT_DIR = Path(__file__).resolve().parents[2] / "src" / "aiaomr" / "measure" / "prompts"

LOADERS = {
    "system": load_system_prompt,
    "skeleton": load_header_prompt,
    "keysig": load_keysig_prompt,
    "structure": load_structure_prompt,
    "rhythm_review": load_review_prompt,
    "route": load_route_prompt,
    "correction": load_correction_prompt,
}

FORBIDDEN = ("真值", "truth", "accuracy", "评测")


def test_registry_covers_every_prompt_file() -> None:
    """prompts/ 下每个模板都必须登记版本，不多不少（新增 prompt 忘记登记会红）。"""
    files = {path.stem for path in PROMPT_DIR.glob("*.md")}
    assert set(prompt_registry.PROMPT_VERSIONS) == files
    assert set(LOADERS) == files


def test_prefix_is_byte_stable_and_version_injected() -> None:
    """V-11：同一版本读两次必须逐字节相等；{{promptVersion}} 必须已替换成注册表版本。"""
    for name, loader in LOADERS.items():
        first, second = loader(), loader()
        assert first == second, name
        assert "{{" not in first, name
        assert prompt_registry.PROMPT_VERSIONS[name] in first, name


def test_every_prompt_has_json_literal_and_example() -> None:
    """V-03：prompt 里必须出现字面量 json 与一个输出示例。"""
    for name, loader in LOADERS.items():
        text = loader()
        assert "json" in text, name
        assert '{"' in text, name


def test_no_truth_or_metrics_in_prompts() -> None:
    """AGENTS 红线：prompt 里不许出现真值/评测指标。"""
    for name, loader in LOADERS.items():
        lowered = loader().lower()
        for token in FORBIDDEN:
            assert token not in lowered, f"{name} 含 {token}"


def test_system_prompt_follows_sp03_pitch_convention() -> None:
    """SP-03：低音谱号书写音高比发声音高高一个八度；旧口径"没有八度移调"必须消失。"""
    text = load_system_prompt()
    assert "高一个八度" in text
    assert "没有八度移调" not in text


def test_rhythm_review_prefix_forbids_pitch_but_is_loaded() -> None:
    """AD-06：复审前缀必须写明禁止音高信息，并且自身读完仍稳定。"""
    text = load_review_prompt()
    assert "禁止输出任何音高信息" in text
    # "pitch" 只许作为禁止词出现，不能出现在要求输出的字段里。
    pitch_lines = [line for line in text.splitlines() if "pitch" in line]
    assert pitch_lines
    assert all("禁止输出任何音高信息" in line for line in pitch_lines), pitch_lines
