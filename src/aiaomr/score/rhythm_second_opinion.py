"""A1 节奏第二意见：模型时值和错的小节用几何五线谱节奏兜底（规格 R-21）。

只兜底、不改音符：只有几何读数 ok、`sumMatches`、无 `abstain` 且"模型音符拍数 == 几何
非休止拍数"才采纳；任一条不满足就原样保留并写进 `skipped`（报警不阻断）。
"""

from __future__ import annotations

from concurrent.futures import ProcessPoolExecutor
from dataclasses import dataclass

import cv2
import numpy as np

from ..kernel.contracts import MeasureRead, Skeleton, System
from ..kernel.ir import Beat, TimeSignature
from . import geometry_jobs
from .locate.page import detection_gray
from .locate.preprocess import adaptive_cut
from .rhythm_second_opinion_cache import (
    SECOND_OPINION_BAND_DEG as _SECOND_OPINION_BAND_DEG,
)
from .rhythm_second_opinion_cache import (  # noqa: F401 - to_cache/from_cache 兼容 re-export
    from_cache,
    to_cache,
)
from .staff.rhythm import read_system_rhythm
from .staff.rhythm_types import REST_UNKNOWN, MeasureRhythm, RhythmBeat, quality_of
from .verify.invariants import check_bar_duration, effective_ts, expected_ticks, ticks_of

_SECOND_OPINION_SERIAL_TASKS = 2
#: 视频尺度（class 5 播放器截图 deg≈17）才启用 TAB anchor 补回符头；class-3 deg≈35.5 不变。
_VIDEO_RHYTHM_DEG_MAX = 24.0
#: 视频尺度 tie 弧会穿过符干自由端，被符尾计数器当成额外钩（实测把八分读成 32 分）；
#: 只在"tie 后半 + 无横梁 + 3 钩"时按八分处理，class-3 不进入。
_VIDEO_TIE_FLAG_HOOKS = 3


def _init_worker() -> None:
    """worker 初始化：OpenCV 内部线程收到 1（外层已按谱带分进程，避免过度订阅）。"""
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


@dataclass(frozen=True)
class _BandRead:
    """一个系统带要读的系统几何 + 该页整页 cut；class-3 默认路径 `cut=None`（旧行为）。"""
    system: System
    cut: float | None


def _read_task(payload: tuple[bytes, str, list[dict], float | None]) -> list[MeasureRhythm]:
    """子进程入口：谱线带 PNG + 系统 JSON + 拍号 + 该页 cut → 该系统的逐小节几何节奏。"""
    png, system_json, signatures, cut = payload
    band = cv2.imdecode(np.frombuffer(png, np.uint8), cv2.IMREAD_GRAYSCALE).astype(np.float32)
    system = System.model_validate_json(system_json)
    time_signatures = [TimeSignature.model_validate(item) for item in signatures]
    return list(read_system_rhythm(band, system, time_signatures, cut=cut))


def _bands_iter(pageset, images: list, wanted: set[int]):
    """惰性产目标小节的谱带：每页只转一次灰度、只算一次整页 cut，供流式提交（C4）。"""
    for page, image in zip(pageset.pages, images):
        systems = [system for system in page.systems
                   if any(box.index in wanted for box in system.measures)]
        if systems:
            video_scale = 0.0 < page.deg <= _VIDEO_RHYTHM_DEG_MAX
            # class-5 视频尺度：PIL 图先彩色/UI 置白；数组输入（测试/回放）走旧 _gray。
            gray = (detection_gray(image)
                    if video_scale and hasattr(image, "convert") else _gray(image))
            page_cut = adaptive_cut(gray) if video_scale else None
            for system in systems:
                band, sub_system = _system_band(gray, system, page.deg)
                yield band, _BandRead(system=sub_system, cut=page_cut)


def _expected_bands(pageset, wanted: set[int]) -> int:
    """与 `_bands_iter` 同口径的系统带数量（提交前决定串行/池/worker 数，不做像素工作）。"""
    return sum(1 for page in pageset.pages for system in page.systems
               if any(box.index in wanted for box in system.measures))


def _payload_of(
    band: tuple[np.ndarray, _BandRead], signatures
) -> tuple[bytes, str, list[dict], float | None]:
    """一个谱带 + 系统几何 + 拍号 + 该页 cut → 子进程 payload（PNG 无损 8U，比 raw 小两个数量级）。"""
    data, read = band
    return (cv2.imencode(".png", data)[1].tobytes(),
            read.system.model_dump_json(), signatures, read.cut)


def submit_geometry(pageset, images: list, time_signatures, measures) -> geometry_jobs.GeometryJob:
    """提交几何读数（不等结果）；优先复用 locate 阶段预热好的池并流式提交（T22b/T22c）。"""
    wanted = set(measures)
    expected = (0 if not wanted or pageset is None or not images
                else _expected_bands(pageset, wanted))
    factory = (lambda: _bands_iter(pageset, images, wanted)) if expected else (lambda: iter(()))
    return geometry_jobs.submit_geometry(
        measures, factory, expected, time_signatures, _payload_of, _read_task,
        executor_factory=ProcessPoolExecutor, initializer=_init_worker,
        serial_tasks=_SECOND_OPINION_SERIAL_TASKS)


def collect_geometry(job: geometry_jobs.GeometryJob) -> dict[int, MeasureRhythm]:
    """等几何读数并汇总（只保留 `wanted` 小节）；共享预热池不在 collect 里关闭。"""
    return geometry_jobs.collect_geometry(
        job, lambda band, read: read_system_rhythm(
            band, read.system, job.time_signatures, cut=read.cut))


def abort_geometry(job: geometry_jobs.GeometryJob) -> None:
    """放弃未收集的几何任务（异常路径）：共享预热池只丢句柄、不关。"""
    geometry_jobs.abort_geometry(job)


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
    """模型音数与几何不一致时，用几何节奏 + TAB 机器值重建该小节（RD-14 同一条路）。

    任一前提不满足返回 None（保留模型读数，不猜）。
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


_CONSENSUS_KEYS = ("page_clean", "band_clean", "band_adopted", "disagreements")


def _clean(rhythm: MeasureRhythm) -> bool:
    """符号全判出、小节和自洽且无 abstain：补充窗口不再重读（重读只用于补漏检）。"""
    return rhythm.status == "ok" and rhythm.sumMatches is True and rhythm.abstain is None


def _consensus_stats(stats: dict | None) -> dict:
    """stats 出参骨架：调用方可传空 dict 收集，None 时内部丢掉（不改变返回类型）。"""
    if stats is None:
        return {key: [] for key in _CONSENSUS_KEYS}
    for key in _CONSENSUS_KEYS:
        stats.setdefault(key, [])
    return stats


def refine_rhythms_with_tab_onsets(
    pageset, images: list, time_signatures, rhythms: dict[int, MeasureRhythm],
    blocks_by_measure: dict[int, list[dict]], stats: dict | None = None,
) -> dict[int, MeasureRhythm]:
    """class-5 视频尺度节奏修复：TAB anchor 补漏 + page/band 双 cut 共识（P0b）。

    每个系统带用两种阈值各读一次：整页 cut（P0）与旧 band 自适应 cut（`cut=None`）。
    逐小节优先 page 版——page 不 clean 而 band clean 时采纳 band 版（消 P0 单值回归）；
    两版都 clean 但读数不同只记 `stats["disagreements"]`，不静默替换。
    `stats` 另记 `page_clean`/`band_clean`/`band_adopted` 小节号；只在 `deg<=24` 启用。
    """
    from .verify.onset_anchor import onsets_of_blocks

    statistics = _consensus_stats(stats)
    updated = dict(rhythms)
    for page_number, page in enumerate(pageset.pages, start=1):
        gray = None
        page_cut = None
        for system in page.systems:
            deg = system.deg
            if deg <= 0 or deg > _VIDEO_RHYTHM_DEG_MAX:
                continue
            if gray is None:
                # 该页灰度/cut 只算一次；PIL 图彩色置白，数组输入走旧 _gray。
                image = images[page_number - 1]
                gray = (detection_gray(image) if hasattr(image, "convert")
                        else _gray(image))
                page_cut = adaptive_cut(gray)
            onsets = []
            for box in system.measures:
                blocks = blocks_by_measure.get(int(box.index)) or []
                if blocks:
                    onsets.extend(onsets_of_blocks({int(box.index): blocks}, deg))
            if onsets:
                band, sub_system = _system_band(gray, system, deg)
                page_reads = read_system_rhythm(
                    band, sub_system, time_signatures,
                    onsets=onsets, supplementary=onsets, cut=page_cut)
                band_reads = read_system_rhythm(
                    band, sub_system, time_signatures,
                    onsets=onsets, supplementary=onsets)
                for page_measure, band_measure in zip(page_reads, band_reads):
                    index = int(page_measure.measure)
                    page_ok = _clean(page_measure)
                    band_ok = _clean(band_measure)
                    if page_ok:
                        statistics["page_clean"].append(index)
                    if band_ok:
                        statistics["band_clean"].append(index)
                    if page_ok and band_ok and page_measure != band_measure:
                        statistics["disagreements"].append(index)
                    current = updated.get(index)
                    if current is not None and _clean(current):
                        # 补充窗口只补"可疑"读数；干净小节不覆盖（m31 实测：重读可能更差）。
                        continue
                    if page_ok or not band_ok:
                        updated[index] = _repair_video_tie_flags(page_measure, time_signatures)
                    else:
                        statistics["band_adopted"].append(index)
                        updated[index] = _repair_video_tie_flags(band_measure, time_signatures)
            retry = [int(box.index) for box in system.measures
                     if updated.get(int(box.index)) is not None
                     and updated[int(box.index)].abstain == REST_UNKNOWN
                     and not _clean(updated[int(box.index)])]
            if retry:
                # 系统带 cut 与整页 cut 可能差 1 级（m31）：只对仍 rest_unknown 且不 clean 的用整页重读。
                for measure in read_system_rhythm(
                        gray, system, time_signatures, cut=page_cut):
                    index = int(measure.measure)
                    if index in retry and _clean(measure):
                        updated[index] = _repair_video_tie_flags(measure, time_signatures)
    return updated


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
