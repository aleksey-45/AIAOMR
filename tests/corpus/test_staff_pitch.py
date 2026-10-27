"""五线谱"按线定音高"的真图回归（规格 §2.11 SP-01..08；离线，只读 fixtures）。

样本：`tests/fixtures/staff/`（当前测试集某首歌第 1 页的系统裁片 + `manifest.json`）。
样本是哪首歌、几个系统、几个盒、几个音**全部从 manifest 数出来**，测试里不写死；
换样本只换 fixtures，不改这个文件。

真值口径：manifest 的 `pitches` 是**发声音高**（MIDI，= 书写 − clefTranspose）。

- A 段（不依赖被测模块）：manifest 与裁片尺寸 / 谱线位置 / 可选真值导出的对应关系；
- B 段（等 staff-geometer 交付后）：用 `tools/review/check_staff_pitch.py` 对
  `score/staff/read.py::read_system` 打分，锁住三条验收门——音符召回 ≥ 0.95（分母 = 真值
  音符数）、盒子全对按任务 2 的 12/17 比例（分母 = 样本盒数）、纯休止盒判出音高数 = 0。
  被测模块还没出现时 B 段整体 skip，不算失败。
- 任务 5（临时记号识别）追加：51/51、15/15、0 误检、0 abstain，m13 的真降号音要判成
  发声 30 且 evidence 是降号类别；识别统计（evidence 计数 / sharp-flat-natural-unknown）
  必须自洽。这几条在临时记号实现落地前是红的（先红后绿）。

可选真值导出：设环境变量 `AIAOMR_STAFF_TRUTH` 指向 `tools/dump.mjs` 导出的 JSON
（`out/` 不入库），A 段会额外锁一条"manifest 的 pitches == 真值逐小节重算"；没设时该条 skip。
"""

from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "review" / "check_staff_pitch.py"
TRUTH_EXPORT = (
    Path(os.environ["AIAOMR_STAFF_TRUTH"]) if os.environ.get("AIAOMR_STAFF_TRUTH") else None
)

# 验收门（任务 2 B 段）：不放宽；分母一律从 fixtures 数出来。
GATE_NOTE_RECALL = 0.95
GATE_BOX_EXACT_SOURCE = "12/17"
GATE_BOX_EXACT_RATE = 12 / 17


def _cases():
    from tests.fixtures.staff import load_cases

    return load_cases()


def _module_available() -> bool:
    try:
        import aiaomr.score.staff.read  # noqa: F401
        import aiaomr.score.locate.staff.heads  # noqa: F401
    except ImportError:
        return False
    return True


HAS_READER = _module_available()
REQUIRES_READER = pytest.mark.skipif(
    not HAS_READER,
    reason="等 staff-geometer 交付 aiaomr.score.staff.read / locate.staff.heads",
)
REQUIRES_TRUTH_EXPORT = pytest.mark.skipif(
    TRUTH_EXPORT is None or not TRUTH_EXPORT.exists(),
    reason="需要环境变量 AIAOMR_STAFF_TRUTH 指向 tools/dump.mjs 导出的真值 JSON",
)

#: 真图验收：跑一次要几十秒，日常开发用 `-m "not slow"` 跳过。
pytestmark = pytest.mark.slow



# ---------------------------------------------------------------- A 段：样本与真值


def test_cases_are_consistent() -> None:
    """样本自身自洽：系统名唯一、每个系统 5 条谱线、盒号全局连续。"""
    cases = _cases()

    assert cases, "没有样本：tests/fixtures/staff/manifest.json 缺失或为空"
    assert len({case.name for case in cases}) == len(cases)
    for case in cases:
        assert case.arr.ndim == 2, case.name
        assert len(case.system.staffLines) == 5, f"{case.name}: 谱线不是 5 条"
        assert len(case.system.measures) == len(case.measures), case.name

    indices = [measure.index for case in cases for measure in case.measures]
    assert indices == list(range(indices[0], indices[0] + len(indices))), (
        f"盒号必须全局连续递增，实际 {indices}"
    )


def test_images_match_manifest_crop_boxes() -> None:
    """裁片尺寸必须等于 manifest 的 cropBox 宽高；坐标平移后 y0/y1/谱线落在裁片内。"""
    manifest = json.loads((ROOT / "tests" / "fixtures" / "staff" / "manifest.json")
                          .read_text(encoding="utf-8"))
    cases = {case.name: case for case in _cases()}

    for entry in manifest["systems"]:
        left, top, right, bottom = entry["cropBox"]
        case = cases[entry["name"]]
        assert case.arr.shape == (int(bottom - top), int(right - left)), entry["name"]
        assert case.system.y0 == entry["y0"] - top
        assert case.system.y1 == entry["y1"] - top
        assert case.system.staffLines == [line - top for line in entry["staffLines"]]


def test_staff_lines_match_detected_lines() -> None:
    """每条 staffLines 都要真的压着一条横向墨线（±1 px；谱线可能 2–3 px 厚）。"""
    from aiaomr.score.locate.preprocess import line_runs

    for case in _cases():
        runs = line_runs(case.arr)
        assert len(runs) >= 5, f"{case.name}: 只检出 {len(runs)} 条墨线"
        for row in case.system.staffLines:
            near = [run.center for run in runs if abs(run.center - row) <= 1.0]
            assert len(near) == 1, f"{case.name}: 谱线 y={row} 附近检出 {near}"


def test_manifest_measure_boxes_are_well_formed() -> None:
    """每个盒：multiRest = 真值小节条数；多小节休止盒没有符头；pitches 升序且是有效 MIDI。"""
    seen: list[int] = []
    rest_boxes = 0

    for case in _cases():
        for measure in case.measures:
            assert measure.multi_rest == len(measure.truth_measures) >= 1, (
                case.name, measure.index, measure.multi_rest, measure.truth_measures
            )
            if len(measure.truth_measures) > 1:
                # 多小节休止在谱面上只是一条休止条，不会有符头。
                assert measure.pitches == (), (
                    f"{case.name} 盒{measure.index}: 多小节休止下不该有期望音高 {measure.pitches}"
                )
            assert list(measure.pitches) == sorted(measure.pitches), (case.name, measure.index)
            assert all(0 <= pitch <= 127 for pitch in measure.pitches), (case.name, measure.index)
            if measure.is_rest_only:
                rest_boxes += 1
            seen.extend(measure.truth_measures)

    # 真值小节按顺序覆盖一段连续区间（第 1 页从第 1 小节起时就是 1..N）。
    assert seen == list(range(seen[0], seen[0] + len(seen))), f"真值小节不连续：{seen}"
    assert rest_boxes >= 0


@REQUIRES_TRUTH_EXPORT
def test_manifest_pitches_match_truth_export() -> None:
    """逐盒重算：manifest 的 pitches == 真值逐 beat、逐 note 的发声音高（升序，含连音重复）。"""
    truth = json.loads(TRUTH_EXPORT.read_text(encoding="utf-8"))
    by_index = {int(measure["index"]): measure for measure in truth["measures"]}

    def pitches(measure: dict) -> list[int]:
        return [
            int(note["pitch"])
            for beat in measure.get("beats", [])
            for note in beat.get("notes", [])
        ]

    for case in _cases():
        for box in case.measures:
            expected = sorted(
                pitch for index in box.truth_measures for pitch in pitches(by_index[index])
            )
            assert list(box.pitches) == expected, (case.name, box.index, list(box.pitches), expected)
            if len(box.truth_measures) > 1:
                assert expected == [], f"{case.name} 盒{box.index}: 多小节休止下真值仍有音符"


# ---------------------------------------------------------------- B 段：read_system 打分


@pytest.fixture(scope="module")
def report(nd_cases, patch_read_system) -> dict:
    """直接复用审核工具的打分逻辑（只有一份口径），不在这里再算一遍。

    `read_system` 改成 session 缓存：同一批真图只检测一次，打分逻辑本身照常跑。
    """
    spec = importlib.util.spec_from_file_location("check_staff_pitch_corpus", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    with patch_read_system():
        return module.evaluate_cases(
            nd_cases, total_boxes=sum(len(case.measures) for case in nd_cases)
        )


@REQUIRES_READER
def test_reader_returns_every_box(report: dict) -> None:
    """read_system 不许静默丢盒：每个系统、每个盒都要有结果。"""
    cases = _cases()
    overall = report["overall"]

    assert overall["errors"] == []
    assert overall["missingBoxes"] == []
    assert overall["unexpectedBoxes"] == []
    assert overall["boxes"] == sum(len(case.measures) for case in cases)
    assert overall["expectedNotes"] == sum(
        len(measure.pitches) for case in cases for measure in case.measures
    )


@REQUIRES_READER
def test_note_recall_at_least_95_percent(report: dict) -> None:
    """整体音符召回 ≥ 0.95；分母 = manifest 的真值音符数。"""
    gate = report["gates"]["noteRecall"]

    assert gate["denominator"] == report["overall"]["expectedNotes"]
    assert gate["denominator"] > 0
    assert gate["value"] >= GATE_NOTE_RECALL, (
        f"音符召回 {gate['numerator']}/{gate['denominator']} = {gate['value']:.4f}"
        f" < {GATE_NOTE_RECALL}"
    )


@REQUIRES_READER
def test_box_exact_at_least_12_of_17_rate(report: dict) -> None:
    """盒子全对按任务 2 的 12/17 比例判定；分母 = 样本盒数。"""
    gate = report["gates"]["boxExact"]

    assert gate["denominator"] == report["overall"]["boxes"] > 0
    assert gate["applicable"] is True
    assert gate["rate"] >= GATE_BOX_EXACT_RATE, (
        f"盒子全对 {gate['value']}/{gate['denominator']} = {gate['rate']:.4f}"
        f" < {GATE_BOX_EXACT_SOURCE} = {GATE_BOX_EXACT_RATE:.4f}"
    )


@REQUIRES_READER
def test_pure_rest_boxes_have_no_pitches(report: dict) -> None:
    """纯休止盒（多小节休止 / 整小节休止）判出的音高数必须是 0：不许把印刷数字/休止条当符头。"""
    expected_rest_boxes = sum(
        1 for case in _cases() for measure in case.measures if measure.is_rest_only
    )
    gate = report["gates"]["restBoxesClean"]

    assert gate["denominator"] == expected_rest_boxes
    assert gate["value"] == gate["denominator"], (
        f"纯休止盒有 {gate['denominator'] - gate['value']}/{gate['denominator']} 个被判出了音符"
    )


@REQUIRES_READER
def test_abstains_carry_reason(report: dict) -> None:
    """SP-08：abstain 必须带原因；有 abstain 时原因不能是占位的 "unknown"。"""
    notes = [
        note
        for system in report["systems"]
        for note in system.get("notes", [])
        if note["pitch"] is None
    ]

    assert len(notes) == report["overall"]["abstainTotal"]
    reasons = [note.get("abstain") for note in notes]
    assert all(reason and reason != "unknown" for reason in reasons), reasons


# ---- 任务 5：临时记号识别后的验收门（0 abstain / 全对 / m13 判成 30） ----


@REQUIRES_READER
def test_accidental_support_gives_full_recall(report: dict) -> None:
    """临时记号识别补上之后：51/51、15/15、0 误检、0 abstain（分母都从 fixtures 数）。"""
    overall = report["overall"]

    assert overall["expectedNotes"] > 0
    assert overall["abstainTotal"] == 0, f"仍有 {overall['abstainTotal']} 个 abstain：{overall['abstains']}"
    assert overall["falsePositives"] == 0, f"有 {overall['falsePositives']} 个误检音"
    assert overall["matchedNotes"] == overall["expectedNotes"], (
        f"召回 {overall['matchedNotes']}/{overall['expectedNotes']}"
    )
    assert overall["boxExact"] == overall["boxes"], (
        f"盒子全对 {overall['boxExact']}/{overall['boxes']}"
    )
    assert report["gates"]["abstainFree"]["pass"] is True


@REQUIRES_READER
def test_accidental_note_resolved(report: dict) -> None:
    """m13 的真降号音（书写 G♭2 → 发声 30）要判出来，且 evidence 是降号类别。

    盒号不写死：从 manifest 找 `truthMeasures == (13,)` 的那个盒。
    """
    case = next(case for case in _cases() if any(m.truth_measures == (13,) for m in case.measures))
    measure = next(m for m in case.measures if m.truth_measures == (13,))
    box = next(
        box for system in report["systems"] for box in system["detail"] if box["box"] == measure.index
    )

    assert 30 in measure.pitches, "manifest 里 m13 的期望音高应当包含 30"
    assert 30 in box["actual"], f"m13 没判出 30：{box['actual']}"
    assert box["exact"], f"m13 盒未全对：命中 {box['matched']}/{len(box['expected'])}"

    notes = [
        note
        for system in report["systems"]
        for note in system.get("notes", [])
        if note["measure"] == measure.index and note["pitch"] == 30
    ]
    assert notes, "m13 盒里找不到发声音高 30 的音符"
    evidence = (notes[0].get("evidence") or "").lower()
    assert "flat" in evidence, f"m13 的降号 evidence 不对：{evidence!r}"


@REQUIRES_READER
def test_evidence_statistics_are_consistent(report: dict) -> None:
    """识别统计自洽：evidence 计数之和 = 检出音符数；四个临时记号类别都有计数；逐音都带 evidence。"""
    overall = report["overall"]
    evidence = overall["evidence"]
    notes = [note for system in report["systems"] for note in system.get("notes", [])]

    assert sum(evidence.values()) == overall["noteCandidates"] == len(notes)
    assert set(overall["accidentalKinds"]) == {"sharp", "flat", "natural", "unknown"}
    assert all(note.get("evidence") for note in notes), "有音符没带 evidence"
    for system in report["systems"]:
        assert sum(system["evidence"].values()) == len(system.get("notes", [])), system["name"]



@REQUIRES_READER
def test_reading_is_deterministic(nd_cases, read_system_results) -> None:
    """同一份输入重复调用结果必须一致（不许有随机采样/未固定种子）。

    基准用 session 缓存算出的那次结果，第二次在这里独立重算——两次仍是独立计算。
    """
    from aiaomr.score.staff.read import read_system

    for case in nd_cases:
        first = [
            [int(pitch) for pitch in pitch_set.pitches]
            for pitch_set in read_system_results[case.name]
        ]
        second = [
            [int(pitch) for pitch in pitch_set.pitches]
            for pitch_set in read_system(
                case.arr, case.system, case.key_signatures, case.clef_transpose, case.deg
            )
        ]
        assert first == second, case.name
