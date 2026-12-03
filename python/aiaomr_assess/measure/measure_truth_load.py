"""measure truth 解析/缓存（从 measure_truth.py 拆出）。"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[3]


TICKS_PER_BEAT = 480


PYGUITARPRO_TICKS_PER_BEAT = 960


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
    warnings: list[str] = field(default_factory=list)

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

    def to_json(self) -> dict[str, Any]:
        return {
            "path": self.path,
            "ticks_per_beat": self.ticks_per_beat,
            "string_count": self.string_count,
            "notes_total": self.notes_total,
            "rest_beats": self.rest_beats,
            "tie_in_total": self.tie_in_total,
            "slide_notes_total": self.slide_notes_total,
            "hammer_notes_total": self.hammer_notes_total,
            "duration_histogram": dict(sorted(self.duration_histogram.items())),
            "multi_voice_measures": list(self.multi_voice_measures),
            "bar_mismatches": [dict(item) for item in self.bar_mismatches],
            "warnings": list(self.warnings),
        }


_CACHE: dict[tuple[str, int, int], MeasureTruth] = {}


def _duration_ticks(duration: Any, ticks_per_beat: int = TICKS_PER_BEAT) -> int:
    value = int(getattr(duration, "value", 0) or 0)
    if value <= 0:
        return 0
    ticks = (ticks_per_beat * 4) // value
    if getattr(duration, "isDotted", False):
        ticks = ticks * 3 // 2
    tuplet = getattr(duration, "tuplet", None)
    enters = int(getattr(tuplet, "enters", 1) or 1)
    times = int(getattr(tuplet, "times", 1) or 1)
    if enters not in (0, 1):
        ticks = ticks * times // enters
    return int(ticks)


def _onset_tick(start: int, measure_start: int, ticks_per_beat: int = TICKS_PER_BEAT) -> int:
    """PyGuitarPro 的 start 是 960/quarter 全局 tick → 该小节内 480/quarter 相对 tick。"""
    delta = max(0, int(start) - int(measure_start))
    return int(delta * ticks_per_beat // PYGUITARPRO_TICKS_PER_BEAT)


def _time_signature_to_json(time_signature: Any) -> dict[str, int]:
    if time_signature is None:
        return {"beats": 4, "beat_type": 4}
    return {
        "beats": int(time_signature.numerator),
        "beat_type": int(time_signature.denominator.value),
    }


def _bar_ticks(time_signature: dict[str, int], ticks_per_beat: int) -> int:
    beats = int(time_signature.get("beats", 4))
    beat_type = int(time_signature.get("beat_type", 4)) or 4
    # 一个 tick 基准是四分音符：bar = beats * (4 / beat_type) * ticks_per_beat
    return int(beats * ticks_per_beat * 4 / beat_type)


def _internal_string(py_string: int, string_count: int) -> int:
    """PyGuitarPro string (1=最高弦) → 计划口径 GP5 TAB (1=最低弦)。"""
    value = int(string_count) - int(py_string) + 1
    return max(1, value)


def _slide_names(note: Any) -> list[str]:
    """GP5 `note.effect.slides` → 稳定排序的 SlideType 名列表（`none` 不记）。"""
    effect = getattr(note, "effect", None)
    names: list[str] = []
    for slide in getattr(effect, "slides", None) or []:
        name = getattr(slide, "name", None) or str(slide)
        if name and name != "none" and name not in names:
            names.append(name)
    return sorted(names)


def _hammer(note: Any) -> bool:
    """GP5 `note.effect.hammer`（击/勾弦目标音置位）。"""
    return bool(getattr(getattr(note, "effect", None), "hammer", False))


def load_measure_truth_json(path: Path) -> MeasureTruth:
    """解析用户手写 truth JSON（视频里那份谱面的真值；格式见 assessment/V/hanabi/truth/truth-user.json）。

    口径：
    - `beats[].ticks` 是**该拍时值**（用户 truth 用 960/quarter），本层统一缩放到 480/quarter；
    - 拍序即时间顺序（没有绝对 onset 字段），逐拍累加得到小节内 tick；
    - `notes[].string` 已是 1=最低音弦；`tie`=本音向后连（tie_out）、
      `tieFromPrevious`=本音是延续音（tie_in）；
    - 多小节休止格的压缩由 skeleton expected 的 display_model 决定（structure 仍用同目录 gp5）。
    """
    import json

    data = json.loads(path.read_text(encoding="utf-8"))
    raw_measures = data.get("measures") or []
    if not raw_measures:
        raise MeasureTruthError(f"user truth 没有 measures: {path}")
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
            beats.append({"tick": round(raw_onset * scale),
                          "duration_ticks": ticks, "rest": is_rest,
                          "notes": notes_json})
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
    warnings = [("measure truth 来自用户手写 JSON（以视频谱面为准）；"
                 "同曲 gp5 是另一份转写，仅用于显示格结构")]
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
                        warnings=warnings)


def resolve_truth_path(unit_path: Path) -> Path:
    """按 manifest.truth 解析 measure truth 路径；缺 manifest 时回退 truth/<unit>.gp5。"""
    import json

    manifest = unit_path / "manifest.json"
    if manifest.is_file():
        data = json.loads(manifest.read_text(encoding="utf-8"))
        truth = data.get("truth") or {}
        rel = truth.get("path")
        if rel:
            return unit_path / rel
    return unit_path / "truth" / f"{unit_path.name}.gp5"


def load_measure_truth(truth_path: Path | str) -> MeasureTruth:
    """解析 measure truth（.gp5 或用户手写 .json）；同一进程内按 (路径,size,mtime) 缓存。"""
    path = Path(truth_path)
    try:
        stat = path.stat()
    except OSError as exc:
        raise MeasureTruthError(f"truth 不存在或不可读: {path} ({exc})") from exc
    cache_key = (str(path.resolve()), stat.st_size, stat.st_mtime_ns)
    cached = _CACHE.get(cache_key)
    if cached is not None:
        return cached

    if path.suffix.lower() == ".json":
        truth_json = load_measure_truth_json(path)
        _CACHE[cache_key] = truth_json
        return truth_json

    try:
        import guitarpro
    except ImportError as exc:  # pragma: no cover - venv 已装
        raise MeasureTruthError("缺少 PyGuitarPro（.venv 未安装 guitarpro）") from exc
    try:
        song = guitarpro.parse(str(path))
    except Exception as exc:
        raise MeasureTruthError(f"GP5 解析失败: {path}: {exc}") from exc
    if not song.tracks:
        raise MeasureTruthError(f"GP5 没有 track: {path}")
    track = song.tracks[0]
    measures = track.measures
    if not measures:
        raise MeasureTruthError(f"GP5 没有小节: {path}")

    strings = getattr(track, "strings", [])
    string_count = len(strings)
    note_type_tie = guitarpro.NoteType.tie

    notes_total = 0
    rest_beats = 0
    tie_in_total = 0
    slide_notes_total = 0
    hammer_notes_total = 0
    duration_histogram: dict[str, int] = {}
    multi_voice_measures: list[int] = []
    bar_mismatches: list[dict[str, Any]] = []
    warnings: list[str] = []
    last_note_by_string: dict[int, dict[str, Any]] = {}
    parsed: list[dict[str, Any]] = []

    for index, measure in enumerate(measures):
        measure_no = index + 1
        header = measure.header
        time_signature = _time_signature_to_json(header.timeSignature)
        bar_ticks = _bar_ticks(time_signature, TICKS_PER_BEAT)
        measure_start = int(getattr(header, "start", 0) or 0)
        active_voices = [voice for voice in measure.voices
                         if any(len(beat.notes) > 0 for beat in voice.beats)]
        if len(active_voices) > 1:
            multi_voice_measures.append(measure_no)

        events: list[tuple[int, Any]] = []
        for voice_index, voice in enumerate(measure.voices):
            for beat in voice.beats:
                events.append((int(getattr(beat, "start", 0) or 0), voice_index, beat))
        events.sort(key=lambda item: (item[0], item[1]))
        beats: list[dict[str, Any]] = []
        for start, _voice_index, beat in events:
            status = getattr(beat, "status", None)
            notes = list(getattr(beat, "notes", []) or [])
            duration_ticks = _duration_ticks(beat.duration)
            is_rest = (not notes) or (
                status is not None and str(status).endswith("rest"))
            beat_json: dict[str, Any] = {
                "tick": _onset_tick(start, measure_start),
                "duration_ticks": duration_ticks,
                "rest": bool(is_rest),
                "notes": [],
            }
            if not is_rest:
                for note in notes:
                    py_string = int(getattr(note, "string", 0) or 0)
                    if py_string <= 0:
                        warnings.append(f"measure {measure_no}: note 无弦号，已跳过")
                        continue
                    internal = _internal_string(py_string, string_count)
                    is_tie = getattr(note, "type", None) == note_type_tie
                    note_json = {
                        "string": internal,
                        "fret": int(getattr(note, "value", 0) or 0),
                        "tie_in": bool(is_tie),
                        "tie_out": False,
                    }
                    slides = _slide_names(note)
                    if slides:
                        note_json["slides"] = slides
                        slide_notes_total += 1
                    if _hammer(note):
                        note_json["hammer"] = True
                        hammer_notes_total += 1
                    if is_tie:
                        tie_in_total += 1
                        previous = last_note_by_string.get(internal)
                        if previous is not None:
                            previous["tie_out"] = True
                        else:
                            warnings.append(
                                f"measure {measure_no}: tie_in 找不到同弦上一音（string={internal}）")
                    last_note_by_string[internal] = note_json
                    beat_json["notes"].append(note_json)
                    notes_total += 1
                duration_key = f"{int(beat.duration.value)}"
                if getattr(beat.duration, "isDotted", False):
                    duration_key += "d"
                duration_histogram[duration_key] = duration_histogram.get(duration_key, 0) + 1
            else:
                rest_beats += 1
            beats.append(beat_json)

        beats.sort(key=lambda item: item["tick"])
        implicit_rest = False
        if not beats:
            # GP5 里整小节空小节可以没有任何 beat：按整小节休止处理（M3 应输出 1 个 rest beat）。
            beats = [{
                "tick": 0,
                "duration_ticks": bar_ticks,
                "rest": True,
                "notes": [],
            }]
            rest_beats += 1
            implicit_rest = True
        total_ticks = sum(int(beat["duration_ticks"]) for beat in beats)
        if total_ticks != bar_ticks:
            bar_mismatches.append({
                "measure": measure_no,
                "sum_duration_ticks": total_ticks,
                "bar_ticks": bar_ticks,
                "time_signature": dict(time_signature),
            })
        parsed.append({
            "index": measure_no,
            "printed": int(getattr(header, "number", measure_no) or measure_no),
            "time_signature": time_signature,
            "bar_ticks": bar_ticks,
            "implicit_rest": implicit_rest,
            "beats": beats,
        })

    if not bar_mismatches:
        warnings.append("所有小节 sum(duration_ticks) == 拍号 bar_ticks")
    truth = MeasureTruth(
        path=_display_path(path),
        ticks_per_beat=TICKS_PER_BEAT,
        string_count=string_count,
        measures=parsed,
        notes_total=notes_total,
        rest_beats=rest_beats,
        tie_in_total=tie_in_total,
        slide_notes_total=slide_notes_total,
        hammer_notes_total=hammer_notes_total,
        duration_histogram=duration_histogram,
        multi_voice_measures=multi_voice_measures,
        bar_mismatches=bar_mismatches,
        warnings=warnings,
    )
    _CACHE[cache_key] = truth
    return truth


def _display_path(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)
