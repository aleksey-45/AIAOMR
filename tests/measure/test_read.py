"""读谱小节层的测试（规格 §2.4 RD-06b、RD-07、RD-04；计划任务 7 的五个用例）。"""

from __future__ import annotations

import json
from pathlib import Path

import pytest
from PIL import Image

from aiaomr.kernel.config import load_config
from aiaomr.kernel.contracts import Crop, MeasureBox, MeasureTask
from aiaomr.kernel.errors import ErrorCode
from aiaomr.measure.align import geometry_strings, pair_blocks_to_notes
from aiaomr.measure.read import build_suffix, max_tokens_for, read_systems
from aiaomr.providers.base import VisionResponse

VALID = {
    "measures": [
        {
            "index": 1,
            "beats": [
                {
                    "duration": "quarter",
                    "dots": 0,
                    "rest": False,
                    "notes": [
                        {"string": 1, "fret": 2, "pitch": 45, "digit": "2", "tieFromPrevious": False}
                    ],
                }
            ],
        },
        {
            "index": 2,
            "beats": [
                {
                    "duration": "eighth",
                    "dots": 0,
                    "rest": False,
                    "notes": [{"string": 4, "fret": 5, "pitch": 33, "digit": "5"}],
                }
            ],
        },
    ]
}


class FakeProvider:
    def __init__(self, contents: list[dict], max_concurrency: int = 4) -> None:
        self.contents = list(contents)
        self.calls = []
        self.caps = type("Caps", (), {"max_concurrency": max_concurrency})()

    def read(self, request):
        self.calls.append(request)
        index = min(len(self.calls) - 1, len(self.contents) - 1)
        return VisionResponse(
            content=json.dumps(self.contents[index], ensure_ascii=False),
            usage={"prompt_tokens": 100, "completion_tokens": 10, "prompt_cache_miss_tokens": 100},
            duration_ms=5,
        )


def make_task(tmp_path: Path, has_clef: bool = True, measures: tuple[int, ...] = (1, 2)) -> MeasureTask:
    Image.new("RGB", (80, 40), "white").save(tmp_path / "crop.png")
    boxes = [
        MeasureBox(index=index, printed=None, x0=10.0 * index, x1=10.0 * (index + 1), width=10.0)
        for index in measures
    ]
    return MeasureTask(
        system=1,
        measures=boxes,
        crop=Crop(
            path=str(tmp_path / "crop.png"),
            box=[0.0, 0.0, 80.0, 40.0],
            kind="system",
            px=3200,
            deg=17.0,
            has_clef=has_clef,
        ),
        hints={"stringCount": 4, "tuning": [28, 33, 38, 43], "page": 1, "measures": list(measures)},
        callId="01s01p01",
    )


def test_valid_response_is_converted_with_string_mapping(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    provider = FakeProvider([VALID])

    results = read_systems([make_task(tmp_path)], provider, cfg)

    assert len(results) == 1
    result = results[0]
    assert result.errorCode is None
    first = result.reads[0].beats[0].notes[0]
    # TAB 排版约定是顶线 = 1 弦（最高音弦），IR 要换算成 1 = 最低弦
    assert first.string == 4
    assert first.pitch == 43 + 2
    assert first.digit is not None and first.digit.value == "2" and first.digit.glyphs == 1
    second = result.reads[1].beats[0].notes[0]
    assert second.string == 1 and second.pitch == 28 + 5


def test_missing_pitch_is_optional_not_an_error(tmp_path: Path) -> None:
    """pitch 是可选的对账项：模型不给也能用调弦 + 品数算出权威音高（F-01）。"""
    content = {"measures": [{"index": 1, "beats": [
        {"duration": "quarter", "notes": [{"string": 2, "fret": 3}]}]}]}
    cfg = load_config("deepseek_flash")
    provider = FakeProvider([content])

    results = read_systems([make_task(tmp_path, measures=(1,))], provider, cfg)

    assert results[0].errorCode is None
    note = results[0].reads[0].beats[0].notes[0]
    assert note.pitchClaim is None
    assert note.string == 3  # GP string 2 → IR string 3
    assert note.pitch == 38 + 3


def test_measure_index_mismatch_is_schema_error(tmp_path: Path) -> None:
    swapped = {"measures": list(reversed(VALID["measures"])),}
    cfg = load_config("deepseek_flash")
    provider = FakeProvider([swapped])

    results = read_systems([make_task(tmp_path)], provider, cfg)

    assert results[0].errorCode is ErrorCode.E_VLM_SCHEMA
    assert any("小节号不匹配" in (call.prompt_suffix or "") for call in provider.calls[1:])
    # 两次 schema 失败都是已付费调用：usage 必须累加进结果，供账本计费（R-06 顺带项）。
    assert results[0].usage == {
        "prompt_tokens": 200, "completion_tokens": 20, "prompt_cache_miss_tokens": 200,
    }


def test_crop_without_clef_is_refused_before_calling_model(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    provider = FakeProvider([VALID])

    with pytest.raises(ValueError):
        read_systems([make_task(tmp_path, has_clef=False)], provider, cfg)
    assert provider.calls == []


def test_two_character_digit_is_one_digit_with_two_glyphs(tmp_path: Path) -> None:
    content = json.loads(json.dumps(VALID))
    content["measures"] = content["measures"][:1]
    content["measures"][0]["beats"][0]["notes"][0]["digit"] = "12"
    cfg = load_config("deepseek_flash")
    provider = FakeProvider([content])

    results = read_systems([make_task(tmp_path, measures=(1,))], provider, cfg)
    note = results[0].reads[0].beats[0].notes[0]

    assert note.digit.value == "12"
    assert note.digit.glyphs == 2
    assert len(results[0].reads[0].beats[0].notes) == 1


def test_max_tokens_follows_rule() -> None:
    assert max_tokens_for("400*measures+800", 8) == 4000
    assert max_tokens_for("400*measures+800", 0) == 1200


def test_concurrency_limit_takes_min_of_config_and_caps() -> None:
    """并发上限必须是 min(配置值, caps)：不许绕过厂商限制（AGENTS 红线、V-07/V-12）。"""
    from types import SimpleNamespace

    from aiaomr.measure.read import concurrency_limit

    cfg = SimpleNamespace(provider=SimpleNamespace(max_concurrency=16))
    low_caps = SimpleNamespace(caps=SimpleNamespace(max_concurrency=3))
    high_caps = SimpleNamespace(caps=SimpleNamespace(max_concurrency=2500))

    assert concurrency_limit(cfg, low_caps) == 3
    assert concurrency_limit(cfg, high_caps) == 16


def test_geometry_strings_override_model_string(tmp_path: Path) -> None:
    """弦号由几何扫描的 TAB 线位置决定；模型报的 string 只作为无几何时的兜底。"""
    cfg = load_config("deepseek_flash")
    task = make_task(tmp_path)
    task.hints["digits"] = {
        1: [{"string": 2, "tied": False}],
        2: [{"string": 3, "tied": False}],
    }
    provider = FakeProvider([VALID])

    results = read_systems([task], provider, cfg)

    first = results[0].reads[0].beats[0].notes[0]
    second = results[0].reads[1].beats[0].notes[0]
    assert first.string == 2
    assert second.string == 3
    # pitch 由几何弦号 + 调弦算：string2 = 33，fret2 = 35
    assert first.pitch == 35


def test_non_rest_beat_without_notes_is_schema_error(tmp_path: Path) -> None:
    """非休止拍却没有音符是模型输出形状错误，必须在 G3 拦下（否则写文件前才报）。"""
    content = json.loads(json.dumps(VALID))
    content["measures"][0]["beats"][0]["notes"] = []
    cfg = load_config("deepseek_flash")
    provider = FakeProvider([content, content])

    results = read_systems([make_task(tmp_path, measures=(1,))], provider, cfg)

    assert results[0].errorCode is ErrorCode.E_VLM_SCHEMA


def test_suffix_injects_clef_key_and_string_names(tmp_path: Path) -> None:
    """提示词必须给全：谱号在稳定前缀里，调号和每根弦的音名在后缀里。"""
    cfg = load_config("deepseek_flash")
    task = make_task(tmp_path, measures=(1,))
    task.hints.update({"keySignature": "BMajor", "clef": "bass", "timeSignature": "6/8"})

    suffix = build_suffix(task, cfg)

    assert "第 1 小节" in suffix
    assert "拍号：6/8" in suffix
    assert "调号：B 大调" in suffix
    assert "第 1 弦 G2(43)" in suffix
    assert "第 4 弦 E1(28)" in suffix
    assert "弦号由程序按数字所在的 TAB 线位置计算" in suffix


def test_suffix_pitch_octave_follows_sp03(tmp_path: Path) -> None:
    """SP-03：低音谱号书写音高比发声音高高一个八度；后缀不许再写"没有八度移调"。"""
    cfg = load_config("deepseek_flash")
    task = make_task(tmp_path, measures=(1,))
    task.hints.update({"keySignature": "BMajor", "clef": "bass", "timeSignature": "4/4"})

    suffix = build_suffix(task, cfg)

    assert "高一个八度" in suffix
    assert "没有八度移调" not in suffix


def test_pair_blocks_to_notes_matches_by_order() -> None:
    """块和音数量一致、没有括号时，按顺序一一对应（A8 用这份对应做对账）。"""
    notes = [{"digit": "3", "tieFromPrevious": False} for _ in range(3)]
    blocks = [{"string": 2, "tied": False} for _ in range(3)]

    assert pair_blocks_to_notes(notes, blocks) == [(0, 0), (1, 1), (2, 2)]


def test_pair_blocks_to_notes_pairs_tied_block_with_tie_continuation() -> None:
    notes = [
        {"digit": "9", "tieFromPrevious": False},
        {"digit": None, "tieFromPrevious": True},
    ]
    blocks = [
        {"string": 2, "tied": False},
        {"string": 1, "tied": True},
    ]

    pairs = pair_blocks_to_notes(notes, blocks)

    # 括号块对连音后半（tieFromPrevious），配对必须单调
    assert pairs == [(0, 0), (1, 1)]


def test_pair_blocks_to_notes_allows_missing_block() -> None:
    """模型漏报一个块时也能配对：六个块对七个音，多出的音不硬配。"""
    notes = [{"digit": "2", "tieFromPrevious": False} for _ in range(7)]
    blocks = [{"string": 2, "tied": False} for _ in range(6)]

    pairs = pair_blocks_to_notes(notes, blocks)

    assert len(pairs) == 6
    assert [block for block, _note in pairs] == list(range(6))
    assert [note for _block, note in pairs] == sorted(note for _block, note in pairs)


def test_pair_blocks_to_notes_empty_blocks_returns_empty() -> None:
    assert pair_blocks_to_notes([{"digit": "2", "tieFromPrevious": False}], []) == []


def test_geometry_pairing_handles_tied_blocks_and_missing_block() -> None:
    """括号块对连音后半；模型把连音后半误报成普通音（少一个块）时也不返回 None。"""
    notes = [
        {"digit": "9", "tieFromPrevious": False},
        {"digit": "9", "tieFromPrevious": False},
        {"digit": "9", "tieFromPrevious": True},
        {"digit": "14", "tieFromPrevious": False},
    ]
    blocks = [
        {"string": 2, "tied": False},
        {"string": 1, "tied": True},
        {"string": 1, "tied": False},
        {"string": 2, "tied": False},
    ]
    assert geometry_strings(notes, blocks, 4) == [2, 1, 1, 2]

    seven = [{"digit": "2", "tieFromPrevious": False} for _ in range(7)]
    six = [{"string": 2, "tied": False} for _ in range(6)]
    assert geometry_strings(seven, six, 4) == [2] * 7


def test_suffix_injects_expected_block_count_only_when_present(tmp_path: Path) -> None:
    cfg = load_config("deepseek_flash")
    task = make_task(tmp_path, measures=(1,))
    assert "数字块" not in build_suffix(task, cfg)

    task.hints["expectedBlockCount"] = 7
    suffix = build_suffix(task, cfg)

    assert "共有 7 个数字块" in suffix
    assert "连音后半用 tieFromPrevious=true" in suffix


def test_suffix_appends_alarm_reread_hints_at_the_end(tmp_path: Path) -> None:
    """非 TAB 报警复读：只追加报警规则与 claim/expected；没有该键时后缀逐字节不变。"""
    cfg = load_config("deepseek_flash")
    plain = make_task(tmp_path, measures=(1,))
    plain.hints["expectedBlockCount"] = 3
    baseline = build_suffix(plain, cfg)

    task = make_task(tmp_path, measures=(1,))
    task.hints["expectedBlockCount"] = 3
    task.hints["alarmReread"] = [
        {"rule": "A1", "measure": 1, "claimed": 48, "expected": 32},
        {"rule": "A4b", "measure": 1, "claimed": "notehead",
         "expected": "digit or tieFromPrevious"},
    ]
    suffix = build_suffix(task, cfg)

    assert suffix.startswith(baseline)
    assert suffix.index("盲读复读报警 A1") > suffix.index("数字块")
    assert "claimed=48" in suffix and "expected=32" in suffix
    assert "A4b" in suffix and "expected=digit or tieFromPrevious" in suffix
    assert '"notes"' not in suffix and '"measures"' not in suffix
