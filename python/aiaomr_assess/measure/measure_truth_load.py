"""measure truth 解析/缓存：`.gp`（纯 Python GPIF）、alphaTab bass 轨 JSON 与用户手写 JSON。"""
from __future__ import annotations

import hashlib
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from ..truth.gp7_truth import GP7TruthError
from ..truth.gp7_truth import read_measure as read_gp7_measure

ROOT = Path(__file__).resolve().parents[3]


TICKS_PER_BEAT = 480


LAYER = "measure"


class MeasureTruthError(RuntimeError):
    """measure truth 读取/换算失败（数据错误，assessment 退出码 2）。"""


@dataclass
class MeasureTruth:
    """一首曲子的逐小节音符事实（1 起；tick 为小节内相对值）。"""

    path: str
    ticks_per_beat: int
    string_count: int
    measures: list[dict[str, Any]] = field(default_factory=list)
    notes_total: int = 0
    rest_beats: int = 0
    tie_in_total: int = 0
    slide_notes_total: int = 0
    hammer_notes_total: int = 0
    duration_histogram: dict[str, int] = field(default_factory=dict)
    multi_voice_measures: list[int] = field(default_factory=list)
    bar_mismatches: list[dict[str, Any]] = field(default_factory=list)
    sha256: str = ""

    def measure(self, index: int) -> dict[str, Any] | None:
        if 1 <= index <= len(self.measures):
            return self.measures[index - 1]
        return None

    def note_count_in_scope(self, cells: list[dict[str, Any]]) -> int:
        total = 0
        for cell in cells:
            for beat in cell.get("beats") or []:
                total += len(beat.get("notes") or [])
        return total


_CACHE: dict[tuple[str, int, int], MeasureTruth] = {}


def _bar_ticks(time_signature: dict[str, int], ticks_per_beat: int) -> int:
    beats = int(time_signature.get("beats", 4))
    beat_type = int(time_signature.get("beat_type", 4)) or 4
    # 一个 tick 基准是四分音符：bar = beats * (4 / beat_type) * ticks_per_beat
    return int(beats * ticks_per_beat * 4 / beat_type)


def load_measure_truth_json(path: Path) -> MeasureTruth:
    """解析 JSON measure truth（P 单元 alphaTab bass 轨导出，或用户手写真值）。

    当前 P 单元示例：assessment/P/bass/aitsura_zenin_dousoukai/truth/aitsura_zenin_dousoukai.json。
    旧用户手写格式示例：assessment/V/bass/hanabi/truth/truth-user.json（hanabi 现行 scoring truth
    已迁为 `truth/hanabi.gp`，该 JSON 仅作辅助核对）。

    口径：
    - `beats[].ticks` 是**该拍时值**（JSON truth 均为 960/quarter），本层统一缩放到 480/quarter；
    - `beats[].duration` 保留 raw truth 的 nominal 时值（GP duration enum：1/2/4/8/16/32/64，
      对应 whole..64th）；`duration_ticks` 是 tuplet/附点缩放后的实际时长（拍位用）；
    - 拍序即时间顺序（没有绝对 onset 字段），逐拍累加得到小节内 tick；
    - `notes[].string` 已是 1=最低音弦；`tie`=本音向后连（tie_out）、
      `tieFromPrevious`=本音是延续音（tie_in）；
    - 多小节休止格的压缩由 skeleton expected 的 display_model 决定（结构 truth 用同目录 `.gp`）。
    """
    import json

    raw = path.read_bytes()
    data = json.loads(raw.decode("utf-8"))
    digest = hashlib.sha256(raw).hexdigest()
    raw_measures = data.get("measures") or []
    if not raw_measures:
        raise MeasureTruthError(f"JSON truth 没有 measures: {path}")
    tuning = data.get("tuning") or []
    string_count = len(tuning) if tuning else 4
    scale = TICKS_PER_BEAT / 960
    notes_total = 0
    rest_beats = 0
    tie_in_total = 0
    slide_notes_total = 0
    hammer_notes_total = 0
    duration_histogram: dict[str, int] = {}
    bar_mismatches: list[dict[str, Any]] = []
    parsed: list[dict[str, Any]] = []
    for position, measure in enumerate(raw_measures):
        measure_no = int(measure.get("index", position + 1))
        signature = measure.get("timeSignature") or {}
        time_signature = {"beats": int(signature.get("numerator", 4)),
                          "beat_type": int(signature.get("denominator", 4))}
        bar_ticks = _bar_ticks(time_signature, TICKS_PER_BEAT)
        beats: list[dict[str, Any]] = []
        raw_onset = 0
        total_ticks = 0
        for beat in measure.get("beats") or []:
            ticks = round(int(beat.get("ticks", 0) or 0) * scale)
            duration = int(beat.get("duration", 0) or 0)
            dots = int(beat.get("dots", 0) or 0)
            is_rest = bool(beat.get("rest"))
            notes_json: list[dict[str, Any]] = []
            for note in beat.get("notes") or []:
                string = int(note.get("string", 0) or 0)
                if string <= 0:
                    raise MeasureTruthError(f"measure {measure_no}: note 无弦号")
                tie_in = bool(note.get("tieFromPrevious"))
                tie_out = bool(note.get("tie"))
                note_json = {"string": string,
                             "fret": int(note.get("fret", 0) or 0),
                             "tie_in": tie_in, "tie_out": tie_out}
                slides = sorted({str(item) for item in (note.get("slides") or [])
                                 if str(item) and str(item) != "none"})
                if slides:
                    note_json["slides"] = slides
                    slide_notes_total += 1
                if bool(note.get("hammer")):
                    note_json["hammer"] = True
                    hammer_notes_total += 1
                notes_json.append(note_json)
                if tie_in:
                    tie_in_total += 1
                notes_total += 1
            if notes_json:
                key = str(duration) + ("d" * dots) if duration else "?"
                duration_histogram[key] = duration_histogram.get(key, 0) + 1
            if is_rest:
                rest_beats += 1
            beat_json: dict[str, Any] = {
                "tick": round(raw_onset * scale),
                "duration_ticks": ticks,
            }
            if duration > 0:
                beat_json["duration"] = duration
            beat_json["rest"] = is_rest
            beat_json["notes"] = notes_json
            beats.append(beat_json)
            raw_onset += int(beat.get("ticks", 0) or 0)
            total_ticks += ticks
        if not beats:
            beats = [{"tick": 0, "duration_ticks": bar_ticks, "rest": True, "notes": []}]
            rest_beats += 1
        if total_ticks != bar_ticks:
            bar_mismatches.append({"measure": measure_no,
                                   "sum_duration_ticks": total_ticks,
                                   "bar_ticks": bar_ticks,
                                   "time_signature": dict(time_signature)})
        parsed.append({"index": measure_no,
                       "printed": measure_no,
                       "time_signature": time_signature,
                       "bar_ticks": bar_ticks,
                       "implicit_rest": False,
                       "beats": beats})
    return MeasureTruth(path=_display_path(path),
                        ticks_per_beat=TICKS_PER_BEAT,
                        string_count=string_count,
                        measures=parsed,
                        notes_total=notes_total,
                        rest_beats=rest_beats,
                        tie_in_total=tie_in_total,
                        slide_notes_total=slide_notes_total,
                        hammer_notes_total=hammer_notes_total,
                        duration_histogram=duration_histogram,
                        multi_voice_measures=[],
                        bar_mismatches=bar_mismatches,
                        sha256=digest)


def resolve_truth_path(unit_path: Path) -> Path:
    """按 manifest.truth 解析 measure truth 路径；缺 manifest 时回退 truth/<unit>.gp。"""
    import json

    manifest = unit_path / "manifest.json"
    if manifest.is_file():
        data = json.loads(manifest.read_text(encoding="utf-8"))
        truth = data.get("truth") or {}
        rel = truth.get("path")
        if rel:
            return unit_path / rel
    return unit_path / "truth" / f"{unit_path.name}.gp"


def load_measure_truth(truth_path: Path | str) -> MeasureTruth:
    """解析 measure truth（`.gp` 或 JSON：alphaTab bass 轨 / 用户手写）；按 (路径,size,mtime) 缓存。"""
    path = Path(truth_path)
    try:
        stat = path.stat()
    except OSError as exc:
        raise MeasureTruthError(f"truth 不存在或不可读: {path} ({exc})") from exc
    cache_key = (str(path.resolve()), stat.st_size, stat.st_mtime_ns)
    cached = _CACHE.get(cache_key)
    if cached is not None:
        return cached

    suffix = path.suffix.lower()
    if suffix == ".json":
        truth_json = load_measure_truth_json(path)
        _CACHE[cache_key] = truth_json
        return truth_json
    if suffix == ".gp":
        try:
            facts = read_gp7_measure(path)
        except GP7TruthError as exc:
            raise MeasureTruthError(f"GP7 truth 解析失败: {path}: {exc}") from exc
        try:
            digest = hashlib.sha256(path.read_bytes()).hexdigest()
        except OSError as exc:
            raise MeasureTruthError(f"truth 不存在或不可读: {path} ({exc})") from exc
        truth_gp = MeasureTruth(path=_display_path(path), sha256=digest, **facts)
        _CACHE[cache_key] = truth_gp
        return truth_gp
    raise MeasureTruthError(
        f"measure truth 只接受 .gp/.json: {path}")


def _display_path(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)
