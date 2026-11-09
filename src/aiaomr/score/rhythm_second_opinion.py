"""A1 节奏第二意见：模型时值和错的小节用几何五线谱节奏兜底（规格 R-21）。

只兜底、不改音符：只有几何读数 `status="ok"`、`sumMatches=True`、无 `abstain`，且
"模型音符拍数 == 几何非休止拍数"时才采纳。音符按顺序挂到几何骨架的非休止拍上；
拍列表/附点/休止结构来自几何证据，拍标记 `prov="derived"`。任一条不满足就原样保留，
并写进 `skipped` 供追溯（报警不阻断）。
"""

from __future__ import annotations

import multiprocessing
import os
from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass

import cv2
import numpy as np

from ..kernel.contracts import MeasureRead, Skeleton, System
from ..kernel.ir import Beat, TimeSignature
from .staff.rhythm import read_system_rhythm
from .staff.rhythm_types import MeasureRhythm, RhythmBeat, quality_of
from .verify.invariants import check_bar_duration, effective_ts, expected_ticks, ticks_of

#: 几何节奏读数只裁到谱线上下各 8 格（检测带最大 pad 6 格 + 符尾窗 1.8 格，留余量）。
_SECOND_OPINION_BAND_DEG = 8.0
#: 任务数不超过它就在本进程读：小页/测试不值得起进程池。
_SECOND_OPINION_SERIAL_TASKS = 2
#: 视频尺度（class 5 播放器截图 deg≈17）才启用 TAB anchor 补回符头；class-3 deg≈35.5 不变。
_VIDEO_RHYTHM_DEG_MAX = 24.0
#: 视频尺度 tie 弧会穿过符干自由端，被符尾计数器当成额外钩（实测把八分读成 32 分）；
#: 只在"tie 后半 + 无横梁 + 3 钩"时按八分处理，class-3 不进入。
_VIDEO_TIE_FLAG_HOOKS = 3


def _init_worker() -> None:
    """进程池 worker 初始化：worker 内 OpenCV 内部线程收到 1。

    外层已经按谱带分进程并行；worker 里再让 OpenCV 每个进程开满 CPU 线程会过度订阅
    （20 worker × 20 线程 = 400 线程），单个模型的 NCC 扫描反而变慢。
    """
    cv2.setNumThreads(1)


def a1_suspect_measures(reads: list[MeasureRead], skeleton: Skeleton) -> list[int]:
    """A1 会报的小节号（复用验算层口径，不另写时值和逻辑）。"""
    return sorted({alarm.measure for alarm in check_bar_duration(reads, skeleton)})


def _gray(image) -> np.ndarray:
    """页图 → 8 位灰度（每页只转一次，多个系统共用）。"""
    return np.asarray(image.convert("L"), dtype=np.uint8)


def _system_band(arr: np.ndarray, system: System, deg: float) -> tuple[np.ndarray, System]:
    """灰度页图裁到该系统的谱线带：上下各 `_SECOND_OPINION_BAND_DEG` 格，有 TAB 带时截在 TAB 前。"""
    staff = [float(line) for line in system.staffLines]
    y_top = max(0, int(np.floor(staff[0] - _SECOND_OPINION_BAND_DEG * deg)))
    y_bottom = min(
        arr.shape[0], int(np.ceil(staff[-1] + _SECOND_OPINION_BAND_DEG * deg)) + 1)
    if system.tabLines:
        y_bottom = min(y_bottom, int(np.floor(system.tabY0)) - 1)
    band = arr[y_top:y_bottom, :]
    shifted = [line - y_top for line in staff]
    sub_system = System(
        id=system.id, page=system.page, y0=shifted[0], y1=shifted[-1],
        staffLines=shifted, tabY0=float(band.shape[0]), tabY1=float(band.shape[0]),
        tabLines=[], measures=list(system.measures),
        headerX0=system.headerX0, headerX1=system.headerX1,
    )
    return band, sub_system


def _read_task(payload: tuple[bytes, str, list[dict]]) -> list[MeasureRhythm]:
    """子进程入口：谱线带 PNG + 系统 JSON + 拍号 → 该系统的逐小节几何节奏。"""
    png, system_json, signatures = payload
    band = cv2.imdecode(
        np.frombuffer(png, dtype=np.uint8), cv2.IMREAD_GRAYSCALE).astype(np.float32)
    system = System.model_validate_json(system_json)
    time_signatures = [TimeSignature.model_validate(item) for item in signatures]
    return list(read_system_rhythm(band, system, time_signatures))


@dataclass
class _GeometryJob:
    """`submit_geometry()` 的句柄：提交不阻塞，`collect_geometry()` 才等 worker 结果。"""
    wanted: set[int]
    bands: list[tuple[np.ndarray, System]]
    time_signatures: list
    serial: bool = False
    pool: ProcessPoolExecutor | None = None
    results: object = None


def submit_geometry(pageset, images: list, time_signatures, measures) -> _GeometryJob:
    """提交几何读数（不等结果）；父进程可在 collect 前做 plan/TAB 准备（T9 重叠）。"""
    wanted = set(measures)
    job = _GeometryJob(wanted, [], time_signatures)
    if not wanted or pageset is None or not images:
        return job
    for page, image in zip(pageset.pages, images):
        systems = [system for system in page.systems
                   if any(box.index in wanted for box in system.measures)]
        if systems:
            gray = _gray(image)
            job.bands.extend(_system_band(gray, system, page.deg) for system in systems)
    if not job.bands or len(job.bands) <= _SECOND_OPINION_SERIAL_TASKS:
        job.serial = True
        return job
    signatures = [signature.model_dump() for signature in time_signatures]
    payloads = [
        (cv2.imencode(".png", band)[1].tobytes(), system.model_dump_json(), signatures)
        for band, system in job.bands
    ]
    pool = None
    try:
        pool = ProcessPoolExecutor(
            max_workers=min(len(payloads), max(2, (os.cpu_count() or 1) * 3 // 4)),
            mp_context=multiprocessing.get_context("spawn"), initializer=_init_worker)
        job.pool = pool
        job.results = pool.map(_read_task, payloads)
    except (OSError, PermissionError):
        # 受限环境（容器/CI/沙箱）起不了进程池/通道：降级串行；worker 业务异常仍在 collect 时抛。
        if pool is not None:
            pool.shutdown(wait=False, cancel_futures=True)
        job.pool = None
        job.serial = True
    return job


def collect_geometry(job: _GeometryJob) -> dict[int, MeasureRhythm]:
    """等几何读数并汇总（只保留 `wanted` 小节；结果顺序与 band 顺序无关）。"""
    if not job.bands:
        return {}
    if job.serial:
        jobs = [read_system_rhythm(band, system, job.time_signatures)
                for band, system in job.bands]
    else:
        try:
            jobs = list(job.results)
        except (OSError, PermissionError):
            jobs = None
        finally:
            job.pool.shutdown(wait=True)
            job.pool = None
        if jobs is None:
            jobs = [read_system_rhythm(band, system, job.time_signatures)
                    for band, system in job.bands]
    return {measure.measure: measure for system_jobs in jobs
            for measure in system_jobs if measure.measure in job.wanted}


def abort_geometry(job: _GeometryJob) -> None:
    """放弃未收集的几何任务（异常路径）：不等 worker，避免进程退出时挂住。"""
    if job.pool is not None:
        job.pool.shutdown(wait=False, cancel_futures=True)
        job.pool = None


def geometry_by_measure(pageset, images, time_signatures, measures) -> dict[int, MeasureRhythm]:
    """只对含目标小节的系统跑几何节奏读数（同步包装；verify 与测试用）。"""
    return collect_geometry(submit_geometry(pageset, images, time_signatures, measures))


def _note_beats(beats: list[Beat]) -> list[Beat]:
    return [beat for beat in beats if beat.notes]


def _rebuild(read: MeasureRead, geometry: MeasureRhythm) -> list[Beat] | None:
    """把模型的音符按顺序挂到几何骨架的拍上；音符拍数对不上返回 None。"""
    model_notes = _note_beats(read.beats)
    geometry_notes = [beat for beat in geometry.beats if not beat.rest]
    if len(model_notes) != len(geometry_notes):
        return None
    if any(beat.duration is None for beat in geometry.beats):
        return None
    evidence = read.beats[0].evidence if read.beats else None
    if evidence is None:
        return None
    rebuilt: list[Beat] = []
    note_index = 0
    for geo_beat in geometry.beats:
        if geo_beat.rest:
            rebuilt.append(Beat(
                duration=geo_beat.duration, dots=geo_beat.dots, rest=True,
                notes=[], prov="derived", evidence=evidence,
            ))
        else:
            model_beat = model_notes[note_index]
            note_index += 1
            rebuilt.append(Beat(
                duration=geo_beat.duration, dots=geo_beat.dots, rest=False,
                notes=list(model_beat.notes), prov="derived",
                evidence=model_beat.evidence,
            ))
    return rebuilt


def _machine_rebuild(read: MeasureRead, geometry: MeasureRhythm, tab, tasks, tuning):
    """模型音数与几何不一致时：用几何节奏 + TAB 机器值重建该小节（RD-14 的同一条路）。

    只在几何完整、TAB 机器块数与几何非休止拍数一致、每块都判出值、重建无 suspicious
    时返回 beats；否则返回 None（保留模型读数，不猜）。
    """
    if tab is None or not tasks or not tuning:
        return None
    found = next(
        ((task, box) for task in tasks for box in task.measures
         if int(box.index) == int(read.index)), None)
    if found is None:
        return None
    task, box = found
    blocks = tab.blocks_by_measure.get(int(read.index)) or []
    labels = tab.machine_labels_by_measure.get(int(read.index)) or []
    if not blocks or len(labels) != len(blocks) or any(label is None for label in labels):
        return None
    from .geometry_measures import build_reads

    subset = task.model_copy(update={"measures": [box]})
    built = build_reads(
        {int(read.index): geometry}, {int(read.index): blocks},
        {int(read.index): labels}, [subset], tuning,
    )
    if built.has_suspicious(int(read.index)):
        return None
    candidate = next((item for item in built.reads if int(item.index) == int(read.index)), None)
    if candidate is None or candidate.unreadable or not candidate.beats:
        return None
    return candidate.beats


def _repair_video_tie_flags(measure: MeasureRhythm, time_signatures) -> MeasureRhythm:
    """视频尺度 tie 后半的符尾误计数修复：tie 弧被当钩 → 32/16 分，按八分处理。"""
    beats: list[RhythmBeat] = []
    changed = False
    for beat in measure.beats:
        evidence = tuple(beat.evidence)
        if (beat.tie and beat.duration in ("16th", "32nd")
                and "beam_layers:0" in evidence
                and f"flag_hooks:{_VIDEO_TIE_FLAG_HOOKS}" in evidence):
            evidence = tuple("flag_hooks:1" if item == f"flag_hooks:{_VIDEO_TIE_FLAG_HOOKS}"
                             else item for item in evidence)
            beats.append(RhythmBeat(x=beat.x, duration="eighth", dots=0,
                                    rest=beat.rest, tie=beat.tie, evidence=evidence))
            changed = True
            continue
        beats.append(beat)
    if not changed:
        return measure
    signature = effective_ts(time_signatures, measure.measure)
    expected = expected_ticks(signature) if signature is not None else 0
    ticks = sum(ticks_of(beat) for beat in beats)
    if expected and ticks == expected:
        matched, reason = True, "complete"
    elif expected and ticks > expected:
        matched, reason = False, "overfilled"
    else:
        matched, reason = False, "underfilled"
    return MeasureRhythm(
        measure=measure.measure, beats=tuple(beats), status=measure.status,
        abstain=measure.abstain, sumMatches=matched, sumReason=reason,
    )


def refine_rhythms_with_tab_onsets(
    pageset, images: list, time_signatures, rhythms: dict[int, MeasureRhythm],
    blocks_by_measure: dict[int, list[dict]],
) -> dict[int, MeasureRhythm]:
    """class-5 视频尺度节奏修复：用 TAB anchor 补回漏检符头（R-20 补充窗口）。

    只在 `deg<=24`（播放器截图，实测 17）启用；class-3（deg≈35.5）不进入，行为不变。
    视频帧里"符头+附点"会粘成一个宽块被基础带弃用，补充 anchor 的 merged-aware 窗口能
    补回（打上花火页 1 d6 的附点四分音符实测）。TAB 块缺失的拍仍不猜，只留可疑。
    """
    from .verify.onset_anchor import onsets_of_blocks

    updated = dict(rhythms)
    for page_number, page in enumerate(pageset.pages, start=1):
        for system in page.systems:
            deg = (system.y1 - system.y0) / 4.0
            if deg <= 0 or deg > _VIDEO_RHYTHM_DEG_MAX:
                continue
            onsets = []
            for box in system.measures:
                blocks = blocks_by_measure.get(int(box.index)) or []
                if blocks:
                    onsets.extend(onsets_of_blocks({int(box.index): blocks}, deg))
            if not onsets:
                continue
            band, sub_system = _system_band(
                _gray(images[page_number - 1]), system, deg)
            for measure in read_system_rhythm(
                    band, sub_system, time_signatures,
                    onsets=onsets, supplementary=onsets):
                updated[int(measure.measure)] = _repair_video_tie_flags(
                    measure, time_signatures)
    return updated


def to_cache(geometry: dict[int, MeasureRhythm]) -> dict:
    """几何节奏读数 → 可落盘的 JSON 结构（按系统裁带版的缓存，跨运行复用）。"""
    measures = {}
    for index, measure in sorted(geometry.items()):
        measures[str(index)] = {
            "status": measure.status,
            "abstain": measure.abstain,
            "sumMatches": measure.sumMatches,
            "sumReason": measure.sumReason,
            "beats": [[beat.x, beat.duration, beat.dots, beat.rest, bool(beat.tie),
                       list(beat.evidence)]
                      for beat in measure.beats],
        }
    return {"version": 6, "bandDeg": _SECOND_OPINION_BAND_DEG, "measures": measures}


def from_cache(data: dict) -> dict[int, MeasureRhythm]:
    """缓存 JSON → 逐小节读数；版本/读数带不符时返回空（当作没缓存）。"""
    if data.get("version") != 6 or data.get("bandDeg") != _SECOND_OPINION_BAND_DEG:
        return {}
    found: dict[int, MeasureRhythm] = {}
    for key, item in data.get("measures", {}).items():
        beats = tuple(
            RhythmBeat(
                x=float(beat[0]), duration=beat[1], dots=int(beat[2]),
                rest=bool(beat[3]), tie=bool(beat[4]), evidence=tuple(beat[5]),
            )
            for beat in item["beats"]
        )
        found[int(key)] = MeasureRhythm(
            measure=int(key), beats=beats, status=item["status"],
            abstain=item["abstain"], sumMatches=item["sumMatches"],
            sumReason=item["sumReason"],
        )
    return found


def merge_reads(
    reads: list[MeasureRead],
    skeleton: Skeleton,
    geometry: dict[int, MeasureRhythm],
    suspects: list[int] | None = None,
    *,
    tab=None,
    tasks=None,
    tuning=None,
) -> tuple[list[MeasureRead], dict]:
    """对 A1 失败的小节采纳几何节奏；返回 (新 reads, 追溯信息)。

    `tab`/`tasks`/`tuning` 给出时，模型音数与几何不一致的小节再走一次
    "几何节奏 + TAB 机器值"重建（`mode="machine"`）；重建失败仍原样保留。
    """
    suspect_set = set(a1_suspect_measures(reads, skeleton) if suspects is None else suspects)
    info: dict = {"suspects": sorted(suspect_set), "adopted": [], "skipped": []}
    if not suspect_set:
        return reads, info
    merged: list[MeasureRead] = []
    for read in reads:
        if read.index not in suspect_set:
            merged.append(read)
            continue
        geo = geometry.get(read.index)
        if geo is None or not quality_of(geo).is_confident:
            info["skipped"].append({"measure": read.index, "reason": "geometry_not_confident"})
            merged.append(read)
            continue
        rebuilt = _rebuild(read, geo)
        machine = False
        if rebuilt is None:
            rebuilt = _machine_rebuild(read, geo, tab, tasks, tuning)
            machine = rebuilt is not None
        if rebuilt is None:
            info["skipped"].append({"measure": read.index, "reason": "note_count_mismatch"})
            merged.append(read)
            continue
        signature = effective_ts(skeleton.timeSignatures, read.index)
        if signature is None:
            info["skipped"].append({"measure": read.index, "reason": "no_time_signature"})
            merged.append(read)
            continue
        before = sum(ticks_of(beat) for beat in read.beats)
        after = sum(ticks_of(beat) for beat in rebuilt)
        expected = expected_ticks(signature)
        if after != expected:
            info["skipped"].append({"measure": read.index, "reason": "sum_mismatch"})
            merged.append(read)
            continue
        if machine:
            mode = "machine"
        else:
            rest_pattern = [beat.rest for beat in read.beats]
            mode = "copy" if (len(rebuilt) == len(rest_pattern)
                              and [beat.rest for beat in rebuilt] == rest_pattern) else "rebuild"
        info["adopted"].append({
            "measure": read.index, "claimed": before, "expected": expected,
            "after": after, "mode": mode,
        })
        merged.append(read.model_copy(update={"beats": rebuilt}))
    return merged, info
