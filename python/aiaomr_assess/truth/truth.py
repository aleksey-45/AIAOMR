"""truth 结构 loader（GP7/GP8 `.gp`，纯 Python GPIF）与显示格换算。

只读 truth/<id>.gp，产出结构事实（小节数、空小节段、拍号/调号变化、repeat/ending），
并按 expected 里冻结的 `display_model` 把 truth 小节映射成「显示格」（谱面上的小节框）：

    display_cells = 空小节段按 display_model 压缩后的格 + 非空小节格

显示格口径见 docs/archive/plan/20261117skeleton_s2_targets.md §1：
`measure_count` 比较的是 `sum(multi_rest_count)`（展开后小节数），不是 `measures.size()`。

正常加载走 `load_truth`（只接受 `.gp`）；旧二进制 truth 的显式 Python 读取已随迁移退役。
本模块不做读谱：只从 truth 读结构，不读图片、不猜图。
"""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

from .gp7_truth import GP7TruthError, read_structure

ROOT = Path(__file__).resolve().parents[3]
DISPLAY_MODEL_KINDS = ("full", "none", "compressed_all", "explicit")
TRUTH_SCOPE_KINDS = ("full", "printed_range")


class TruthError(RuntimeError):
    """truth 读取/换算失败（数据错误，assessment 退出码 2）。"""


@dataclass
class TruthSource:
    """一首曲子的 truth 结构事实。所有 measure 均为 1 起。"""

    path: str
    truth_measures: int
    tempo: int
    string_count: int
    track_count: int = 0              # truth 实际 track 数（当前只读 track 0，不宣称其它轨 truth）
    track_names: list[str] = field(default_factory=list)
    tuning_midi: list[int] = field(default_factory=list)
    empty_runs: list[dict[str, int]] = field(default_factory=list)
    empty_measures: list[int] = field(default_factory=list)
    time_signatures: list[dict[str, int]] = field(default_factory=list)
    key_changes: list[dict[str, Any]] = field(default_factory=list)
    repeats: list[dict[str, Any]] = field(default_factory=list)
    endings: list[dict[str, Any]] = field(default_factory=list)
    notes: list[str] = field(default_factory=list)


_CACHE: dict[tuple[str, int, int], TruthSource] = {}


def load_gp7(truth_path: Path | str) -> TruthSource:
    """解析 `.gp` truth（纯 Python GPIF）；同一进程内按 (路径,size,mtime) 缓存。"""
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
        facts = read_structure(path)
    except GP7TruthError as exc:
        raise TruthError(f"GP7 truth 解析失败: {path}: {exc}") from exc
    truth = TruthSource(path=_display_path(path), **facts)
    _CACHE[cache_key] = truth
    return truth


def load_truth(truth_path: Path | str) -> TruthSource:
    """按 truth 类型加载结构事实：当前只接受 `.gp`。"""
    path = Path(truth_path)
    if path.suffix.lower() == ".gp":
        return load_gp7(path)
    raise TruthError(
        f"truth 只接受 `.gp`: {path}")


def build_display_cells(truth: TruthSource,
                        display_model: dict[str, Any]) -> list[dict[str, Any]]:
    """按冻结的 display_model 把 truth 小节映射为显示格（1 起，跨页连续）。

    返回每格：{index, printed, multi_rest_count, source_measures:[first,last]}。
    printed 取该格第一个来源小节的 truth 序；本语料三首的印刷号与 truth 序一致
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
    total = truth.truth_measures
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
    "load_gp7",
    "load_truth",
    "multi_rest_marks",
    "scoped_cells",
]
