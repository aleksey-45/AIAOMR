"""GP5 truth loader（PyGuitarPro）与显示格换算。

只读 truth/<id>.gp5，产出结构事实（小节数、空小节段、拍号/调号变化、repeat/ending），
并按 expected 里冻结的 `display_model` 把 GP5 小节映射成「显示格」（谱面上的小节框）：

    display_cells = 空小节段按 display_model 压缩后的格 + 非空小节格

显示格口径见 docs/archive/plan/20261117skeleton_s2_targets.md §1：
`measure_count` 比较的是 `sum(multi_rest_count)`（展开后小节数），不是 `measures.size()`。

本模块不做读谱：只从 GP5 读结构，不读图片、不猜图上没有的东西。
"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[3]
DISPLAY_MODEL_KINDS = ("full", "none", "compressed_all", "explicit")
TRUTH_SCOPE_KINDS = ("full", "printed_range")


class TruthError(RuntimeError):
    """truth 读取/换算失败（数据错误，assessment 退出码 2）。"""


@dataclass
class TruthSource:
    """一首曲子的 GP5 truth 结构事实。所有 measure 均为 1 起。"""

    path: str
    gp5_measures: int
    tempo: int
    string_count: int
    tuning_midi: list[int] = field(default_factory=list)
    empty_runs: list[dict[str, int]] = field(default_factory=list)
    empty_measures: list[int] = field(default_factory=list)
    time_signatures: list[dict[str, int]] = field(default_factory=list)
    key_changes: list[dict[str, Any]] = field(default_factory=list)
    repeats: list[dict[str, Any]] = field(default_factory=list)
    endings: list[dict[str, Any]] = field(default_factory=list)
    notes: list[str] = field(default_factory=list)

    def to_json(self) -> dict[str, Any]:
        return {
            "path": self.path,
            "gp5_measures": self.gp5_measures,
            "tempo": self.tempo,
            "string_count": self.string_count,
            "tuning_midi": list(self.tuning_midi),
            "empty_runs": [dict(run) for run in self.empty_runs],
            "empty_measures": list(self.empty_measures),
            "time_signatures": [dict(ts) for ts in self.time_signatures],
            "key_changes": [dict(key) for key in self.key_changes],
            "repeats": [dict(mark) for mark in self.repeats],
            "endings": [dict(mark) for mark in self.endings],
            "notes": list(self.notes),
        }


_CACHE: dict[tuple[str, int, int], TruthSource] = {}


def _key_signature_to_json(key_signature: Any) -> dict[str, Any] | None:
    if key_signature is None:
        return None
    fifths, mode = key_signature.value
    return {"fifths": int(fifths), "major": int(mode) == 0}


def _time_signature_to_json(time_signature: Any) -> dict[str, int] | None:
    if time_signature is None:
        return None
    return {
        "beats": int(time_signature.numerator),
        "beat_type": int(time_signature.denominator.value),
    }


def _measure_is_empty(measure: Any) -> bool:
    beats = measure.voices[0].beats if measure.voices else []
    if not beats:
        return True
    return all(len(beat.notes) == 0 for beat in beats)


def _empty_runs(empty_measures: list[int]) -> list[dict[str, int]]:
    runs: list[dict[str, int]] = []
    for measure in empty_measures:
        if runs and measure == runs[-1]["last"] + 1:
            runs[-1]["last"] = measure
            runs[-1]["count"] += 1
        else:
            runs.append({"first": measure, "last": measure, "count": 1})
    return runs


def load_gp5(truth_path: Path | str) -> TruthSource:
    """解析 GP5 truth；同一进程内按 (路径, size, mtime) 缓存（A1「缓存 run 内」）。"""
    path = Path(truth_path)
    try:
        stat = path.stat()
    except OSError as exc:
        raise TruthError(f"truth 不存在或不可读: {path} ({exc})") from exc
    cache_key = (str(path.resolve()), stat.st_size, stat.st_mtime_ns)
    cached = _CACHE.get(cache_key)
    if cached is not None:
        return cached

    try:
        import guitarpro  # PyGuitarPro；只在 truth loader 里 import
    except ImportError as exc:  # pragma: no cover - venv 已装
        raise TruthError("缺少 PyGuitarPro（.venv 未安装 guitarpro）") from exc

    try:
        song = guitarpro.parse(str(path))
    except Exception as exc:
        raise TruthError(f"GP5 解析失败: {path}: {exc}") from exc
    if not song.tracks:
        raise TruthError(f"GP5 没有 track: {path}")
    track = song.tracks[0]
    measures = track.measures
    if not measures:
        raise TruthError(f"GP5 没有小节: {path}")

    headers = [measure.header for measure in measures]
    empty_measures = [index + 1 for index, measure in enumerate(measures)
                      if _measure_is_empty(measure)]

    time_signatures: list[dict[str, int]] = []
    key_changes: list[dict[str, Any]] = []
    for index, header in enumerate(headers):
        measure = index + 1
        time_signature = _time_signature_to_json(header.timeSignature)
        if time_signature is not None and (
                not time_signatures or time_signatures[-1]["beats"] != time_signature["beats"]
                or time_signatures[-1]["beat_type"] != time_signature["beat_type"]):
            time_signatures.append({"measure": measure, **time_signature})
        key = _key_signature_to_json(header.keySignature)
        if key is not None and (
                not key_changes or key_changes[-1]["fifths"] != key["fifths"]
                or key_changes[-1]["major"] != key["major"]):
            key_changes.append({"measure": measure, **key})

    repeats: list[dict[str, Any]] = []
    endings: list[dict[str, Any]] = []
    for index, header in enumerate(headers):
        measure = index + 1
        if getattr(header, "isRepeatOpen", False):
            repeats.append({"measure": measure, "kind": "repeat_start"})
        repeat_close = int(getattr(header, "repeatClose", -1))
        if repeat_close != -1:
            repeats.append({"measure": measure, "kind": "repeat_end", "times": repeat_close})
        alternative = int(getattr(header, "repeatAlternative", 0))
        if alternative:
            endings.append({"measure": measure, "pass": alternative})
    endings.sort(key=lambda mark: (mark["measure"], mark["pass"]))

    tuning = [int(string.value) for string in getattr(track, "strings", [])]
    notes: list[str] = []
    if not repeats:
        notes.append("truth 无 repeat 起止")
    if not endings:
        notes.append("truth 无 alternate ending")
    notes.append("GP5 truth 不编码导航（Segno/Coda/Fine/DC/DS）、simile、8va；这些只作 review，不伪造")

    truth = TruthSource(
        path=_display_path(path),
        gp5_measures=len(measures),
        tempo=int(getattr(song, "tempo", 0) or 0),
        string_count=len(tuning),
        tuning_midi=tuning,
        empty_runs=_empty_runs(empty_measures),
        empty_measures=empty_measures,
        time_signatures=time_signatures,
        key_changes=key_changes,
        repeats=repeats,
        endings=endings,
        notes=notes,
    )
    _CACHE[cache_key] = truth
    return truth


def build_display_cells(truth: TruthSource,
                        display_model: dict[str, Any]) -> list[dict[str, Any]]:
    """按冻结的 display_model 把 GP5 小节映射为显示格（1 起，跨页连续）。

    返回每格：{index, printed, multi_rest_count, source_measures:[first,last]}。
    printed 取该格第一个来源小节的 GP5 序；本语料三首的印刷号与 GP5 序一致
    （已在审核图上核对），但 expected 仍把它标为 review 用信息，不作为硬门。
    """
    kind = display_model.get("kind")
    if kind not in DISPLAY_MODEL_KINDS:
        raise TruthError(f"display_model.kind 非法: {kind!r}（可选 {DISPLAY_MODEL_KINDS}）")

    if kind == "full":
        raise TruthError("display_model.kind=full 只用于整页无压缩的显式记录；请用 none/explicit")

    runs: dict[int, list[int]] = {}
    if kind == "compressed_all":
        for run in truth.empty_runs:
            runs[run["first"]] = [run["count"]]
    elif kind == "explicit":
        for run in display_model.get("explicit_runs", []):
            first = int(run["first"])
            last = int(run["last"])
            chunks = [int(chunk) for chunk in run.get("chunks", [])]
            if first < 1 or last < first:
                raise TruthError(f"explicit_runs 范围非法: {run}")
            if sum(chunks) != last - first + 1:
                raise TruthError(
                    f"explicit_runs chunks 与范围不一致: {run} sum={sum(chunks)} "
                    f"count={last - first + 1}")
            if not all(chunk >= 1 for chunk in chunks):
                raise TruthError(f"explicit_runs chunks 必须 >=1: {run}")
            runs[first] = chunks

    cells: list[dict[str, Any]] = []
    measure = 1
    total = truth.gp5_measures
    while measure <= total:
        chunks = runs.get(measure)
        if chunks:
            cursor = measure
            for chunk in chunks:
                cells.append({
                    "index": len(cells) + 1,
                    "printed": cursor,
                    "multi_rest_count": chunk,
                    "source_measures": [cursor, cursor + chunk - 1],
                })
                cursor += chunk
            measure += sum(chunks)
        else:
            cells.append({
                "index": len(cells) + 1,
                "printed": measure,
                "multi_rest_count": 1,
                "source_measures": [measure, measure],
            })
            measure += 1
    return cells


def scoped_cells(cells: list[dict[str, Any]], truth_scope: dict[str, Any]) -> list[dict[str, Any]]:
    """按 truth_scope 取出硬门范围内的显示格。

    - full：全部格；
    - printed_range：取来源小节都落在印刷范围内的格（范围外的格只记录）。
    """
    kind = truth_scope.get("kind")
    if kind == "full":
        return list(cells)
    if kind != "printed_range":
        raise TruthError(f"truth_scope.kind 非法: {kind!r}（可选 {TRUTH_SCOPE_KINDS}）")
    if "printed_from" in truth_scope and "printed_to" in truth_scope:
        first, last = truth_scope["printed_from"], truth_scope["printed_to"]
    else:
        first, last = truth_scope.get("printed_range", [0, -1])
    first = int(first)
    last = int(last)
    scoped = [cell for cell in cells
              if cell["source_measures"][0] >= first and cell["source_measures"][1] <= last]
    return scoped


def display_measure_sum(cells: list[dict[str, Any]]) -> int:
    return sum(int(cell["multi_rest_count"]) for cell in cells)


def multi_rest_marks(cells: list[dict[str, Any]],
                     scoped: bool = False) -> list[dict[str, Any]]:
    """从显示格导出 P0 多小节休止标记（count>1 才算 multirest）。"""
    marks: list[dict[str, Any]] = []
    for cell in cells:
        count = int(cell["multi_rest_count"])
        if count <= 1:
            continue
        marks.append({
            "display_index": int(cell["index"]),
            "printed": cell["printed"],
            "count": count,
            "source_measures": list(cell["source_measures"]),
        })
    return marks


def _display_path(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)


__all__ = [
    "DISPLAY_MODEL_KINDS",
    "TRUTH_SCOPE_KINDS",
    "TruthError",
    "TruthSource",
    "build_display_cells",
    "display_measure_sum",
    "load_gp5",
    "multi_rest_marks",
    "scoped_cells",
]
