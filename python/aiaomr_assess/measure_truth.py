"""GP5 measure truth loader：逐小节 beats/notes（TAB 语义）。

口径（docs/plan/20261117measure_plan.md §6.2）：

- tick 以「拍」为基准：expected 固定 `ticks_per_beat = 960`（GP5/PyGuitarPro 原生分辨率，
  quarter=960）；C++ 侧若用别的分辨率，assessment loader 会用小节总时值反推并归一化。
- `tick` 为小节内相对 tick（0 起），`duration_ticks` 为实际时长（附点 ×1.5，连音/三连音按
  tuplet 折算；本语料无 tuplet）。
- 弦号按计划统一成 GP5 TAB 语义：**1 = 最低音弦**。PyGuitarPro 的 `note.string` 是 1=最高弦，
  这里换算 `string = string_count - note.string + 1`。
- 空小节段（多小节休止）在 truth 里是 N 个全休止小节；expected 把它压成 skeleton 的显示格
  （`multi_rest_count=N`，M3 对该格返回空 beats，展开由 M4 负责），与 skeleton expected 的
  `display_model`/`truth_scope` 保持一致。
- tie：GP5 `NoteType.tie` 的 note 是「延续音」，值为同弦上一个音的品；这里标 `tie_in`，
  并把上一个音标 `tie_out`（跨小节也连）。
- 奏法：`note.effect.slides`（GP5 6 种 SlideType）写成 `slides` 列表（无则省略）；
  `note.effect.hammer` 写成 `hammer: true`（无则省略）。语料目前只有 old_man m32 的 2 条 slide。

本模块只读 GP5 truth，不读图片、不猜图上没有的东西。
"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from . import truth as structure_truth

ROOT = Path(__file__).resolve().parents[2]
# C++ measure 契约（include/aiaomr/measure/api.hpp）注释：ticks_per_beat = 每四分音符 tick（GP5 标准 480）。
# expected 统一用 480；PyGuitarPro 原生是 960（quarter），读取时按 960→480 缩放。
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


def build_expected_cells(measure_truth: MeasureTruth,
                         skeleton_expected: dict[str, Any],
                         structure: structure_truth.TruthSource | None = None) -> list[dict[str, Any]]:
    """按 skeleton expected 的 display_model/truth_scope 生成 measure 期望显示格。

    - 多小节休止格（multi_rest_count>1）：beats=[]（M3 只返回空 beats，M4 展开）；
    - 其余格：beats 取自对应 GP5 小节 truth；
    - old_man 只取 truth_scope=印刷 1–38 的 17 格。
    """
    if structure is None:
        structure = structure_truth.load_gp5(ROOT / measure_truth.path)
    display_model = skeleton_expected.get("display_model") or {}
    truth_scope = skeleton_expected.get("truth_scope") or {}
    display_cells = structure_truth.build_display_cells(structure, display_model)
    scoped = structure_truth.scoped_cells(display_cells, truth_scope)
    cells: list[dict[str, Any]] = []
    for cell in scoped:
        first, last = cell["source_measures"]
        multi_rest_count = int(cell["multi_rest_count"])
        if multi_rest_count > 1:
            source_measure = measure_truth.measure(first)
            beats: list[dict[str, Any]] = []
            time_signature = dict(source_measure["time_signature"]) if source_measure else None
            bar_ticks = int(source_measure["bar_ticks"]) if source_measure else None
        else:
            source_measure = measure_truth.measure(first)
            if source_measure is None:
                raise MeasureTruthError(
                    f"display cell {cell['index']} 的来源小节 {first} 超出 truth 范围")
            beats = [dict(beat, notes=[dict(note) for note in beat.get("notes") or []])
                     for beat in source_measure["beats"]]
            time_signature = dict(source_measure["time_signature"])
            bar_ticks = int(source_measure["bar_ticks"])
        cells.append({
            "index": int(cell["index"]),
            "printed": int(cell["printed"]),
            "multi_rest_count": multi_rest_count,
            "source_measures": [int(first), int(last)],
            "time_signature": time_signature,
            "bar_ticks": bar_ticks,
            "beats": beats,
        })
    return cells


def build_measure_expected(unit: str, unit_path: Path,
                           skeleton_expected: dict[str, Any]) -> dict[str, Any]:
    """从 measure truth（gp5 或用户 JSON）+ skeleton expected 生成 expected/measure.json（冻结用）。

    - measure 音符/连音以 manifest.truth 声明的文件为准（hanabi 用手写 JSON：视频谱面真值）；
    - 显示格结构（小节数/多小节压缩/印刷号）仍用同曲 gp5（两份转写的小节结构一致）。
    """
    truth_path = resolve_truth_path(unit_path)
    if not truth_path.is_file():
        raise MeasureTruthError(f"measure truth 缺失: {truth_path}")
    measure_truth = load_measure_truth(truth_path)
    structure_path = unit_path / "truth" / f"{unit}.gp5"
    if not structure_path.is_file():
        if truth_path.suffix.lower() == ".gp5":
            structure_path = truth_path
        else:
            raise MeasureTruthError(
                f"{unit}: 缺 gp5 结构参考 truth/{unit}.gp5（显示格结构需要）")
    structure = structure_truth.load_gp5(structure_path)
    cells = build_expected_cells(measure_truth, skeleton_expected, structure)
    scope = skeleton_expected.get("truth_scope") or {}
    note_count = measure_truth.note_count_in_scope(cells)
    expanded = sum(int(cell["multi_rest_count"]) for cell in cells)
    existing_expected = unit_path / "expected" / "measure.json"
    existing_gated: bool | None = None
    existing_conflicts: dict[str, Any] | None = None
    if existing_expected.is_file():
        try:
            import json

            existing_payload = json.loads(
                existing_expected.read_text(encoding="utf-8"))
            existing_gated = existing_payload.get("gated")
            existing_conflicts = existing_payload.get("truth_conflicts")
        except (OSError, ValueError, json.JSONDecodeError):  # 旧文件损坏时回退默认
            existing_gated = None
    gated_default = str(skeleton_expected.get("class", "P")) == "P"
    gated = bool(existing_gated) if existing_gated is not None else gated_default
    record_only = not gated
    pending: list[str] = []
    if record_only:
        pending.append("record-only：measure 指标只记录，不参与硬门（crop/deterministic/fatal_free 除外）")
    if measure_truth.multi_voice_measures:
        pending.append(
            "truth 有多声部小节（M3 计划要求三连音/多声部 abstain）：" +
            str(measure_truth.multi_voice_measures[:10]))
    if measure_truth.tie_in_total:
        pending.append(
            f"truth 有 {measure_truth.tie_in_total} 个 tie 延续音："
            "TAB 以 (n) 括号印出，预期检测为 tied 块（记录项 tab_tie_notes）")
    if measure_truth.slide_notes_total:
        pending.append(
            f"truth 有 {measure_truth.slide_notes_total} 个带 slide 的音："
            "TAB 斜线检测已接入（P 单元按 tab_slide_notes 硬门核对 expected slides；"
            "V truth 无滑音数据，只记录）")
    if measure_truth.hammer_notes_total:
        pending.append(
            f"truth 有 {measure_truth.hammer_notes_total} 个 hammer 音：检测尚未接入（记录）")
    if measure_truth.bar_mismatches:
        pending.append(f"truth 有 {len(measure_truth.bar_mismatches)} 个小节时值不自洽："
                       + str([item["measure"] for item in measure_truth.bar_mismatches[:8]]))
    full_page = skeleton_expected.get("full_page") or {}
    return {
        "schema_version": 2,
        "layer": LAYER,
        "unit": unit,
        "class": skeleton_expected.get("class", "P"),
        "expected_version": 1,
        "frozen_at": "2026-11-17",
        "gated": gated,
        "record_only": record_only,
        "truth_conflicts": existing_conflicts,
        "ticks_per_beat": measure_truth.ticks_per_beat,
        "truth": {
            "path": truth_path.relative_to(unit_path).as_posix(),
            "gp5_measures": len(measure_truth.measures),
            "string_count": measure_truth.string_count,
            "notes_total": measure_truth.notes_total,
            "rest_beats": measure_truth.rest_beats,
            "tie_in_total": measure_truth.tie_in_total,
            "slide_notes_total": measure_truth.slide_notes_total,
            "hammer_notes_total": measure_truth.hammer_notes_total,
            "duration_histogram": dict(sorted(measure_truth.duration_histogram.items())),
            "bar_mismatches": [dict(item) for item in measure_truth.bar_mismatches],
        },
        "truth_scope": {
            "kind": scope.get("kind"),
            "printed_from": scope.get("printed_from"),
            "printed_to": scope.get("printed_to"),
            "display_cells": int(scope.get("display_cells", len(cells))),
            "sum_multi_rest": int(scope.get("sum_multi_rest", expanded)),
            "note_count": note_count,
        },
        "display_model": skeleton_expected.get("display_model"),
        "full_page": {
            "display_cells": full_page.get("display_cells"),
            "sum_multi_rest": full_page.get("sum_multi_rest"),
            "note_count": measure_truth.notes_total,
            "record_note": "整页超出 truth_scope 的部分不生成 expected cells；只记录 truth 覆盖面",
        },
        "cells": cells,
        "pending": pending,
        "notes": (
            f"tick 基准 ticks_per_beat=960（quarter）；弦号 1=最低音弦（GP5 TAB）。"
            f"truth 共 {len(measure_truth.measures)} 小节 / {measure_truth.notes_total} 音 / "
            f"{measure_truth.rest_beats} 个休止 beat；expected cells={len(cells)}、"
            f"展开小节={expanded}、scope 内音数={note_count}。" +
            ("" if not record_only else "本单元 class!=P：只记录，不硬门（crop/deterministic/fatal_free 除外）。")),
    }


def _display_path(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)


__all__ = [
    "LAYER",
    "TICKS_PER_BEAT",
    "MeasureTruth",
    "MeasureTruthError",
    "build_expected_cells",
    "build_measure_expected",
    "load_measure_truth",
]
