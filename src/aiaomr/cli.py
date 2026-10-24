"""命令行入口（规格 §2.10、§7、§8、§10）。

一条命令把一张（或一叠）谱图跑到 `.gp5`：登记输入 → 定位 → 读骨架 → 读小节 →
验算 → 装配 → 写文件 → 独立审计。

输出契约：stdout 只放事件（NDJSON），stderr 放日志；`events.ndjson` 永远落盘，
`run.finished` 全局恰好一次。退出码：0 成功、1 输入/阶段失败、2 工具失败、3 超预算、130 被中断。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
import time
from datetime import datetime, timezone
from decimal import Decimal
from pathlib import Path

import numpy as np
from PIL import Image

from .events import Emitter, HumanRenderer
from .kernel.config import Config, ConfigError, load_config
from .kernel.contracts import Crop, MeasureRead, MeasureResult, MeasureTask, PageSet
from .kernel.errors import ErrorCode
from .kernel.ir import Audit, Build, IR, KeySignature, Meta, Source
from .measure.crop_plan import plan
from .measure.global_facts import read_key_facts
from .measure.read import read_systems
from .measure.structure import build_page_crops, read_structure
from .providers.base import ProviderError
from .providers.registry import get_provider
from .score.assemble.assemble import assemble
from .score.locate.page import locate as locate_pages
from .score.skeleton.read import apply_structure, read_skeleton
from .score.verify.invariants import check_all
from .writers.audit import audit, audit_passed
from .writers.base import WriterError
from .writers.registry import get_writer

STAGES = ["input", "locate", "skeleton", "read", "verify", "assemble", "write", "audit"]
IMAGE_SUFFIXES = {".png", ".jpg", ".jpeg", ".webp", ".bmp"}


class _Tee:
    """同一份事件同时写字幕流和文件；两边都 flush。"""

    def __init__(self, *streams) -> None:
        self._streams = streams

    def write(self, text: str) -> int:
        for stream in self._streams:
            stream.write(text)
        return len(text)

    def flush(self) -> None:
        for stream in self._streams:
            stream.flush()


class Reporter:
    """事件写到 `events.ndjson`（永远）与 stdout（ndjson 模式）；human 模式另打摘要。"""

    def __init__(self, out_dir: Path, fmt: str) -> None:
        out_dir.mkdir(parents=True, exist_ok=True)
        self.path = out_dir / "events.ndjson"
        self._file = open(self.path, "w", encoding="utf-8", newline="\n")
        self._human = fmt == "human"
        stream = self._file if self._human else _Tee(sys.stdout, self._file)
        self.emitter = Emitter(stream)
        self.renderer = HumanRenderer() if self._human else None

    def emit(self, stage_name: str, event_name: str, level: str = "info", **data):
        record = self.emitter.emit(stage_name, event_name, level=level, **data)
        if self.renderer is not None:
            line = self.renderer.render(record)
            if line:
                print(line, flush=True)
        return record

    def close(self) -> None:
        self._file.flush()
        self._file.close()


def _sha256(paths: list[str]) -> str:
    digest = hashlib.sha256()
    for path in paths:
        with open(path, "rb") as handle:
            for chunk in iter(lambda: handle.read(1 << 20), b""):
                digest.update(chunk)
    return digest.hexdigest()


def _collect_pages(path: str) -> list[str]:
    target = Path(path)
    if target.is_dir():
        pages = sorted(p for p in target.iterdir() if p.suffix.lower() in IMAGE_SUFFIXES)
        if not pages:
            raise ConfigError(f"目录里没有图片：{target}")
        return [str(p) for p in pages]
    if not target.exists():
        raise ConfigError(f"输入不存在：{target}")
    if target.suffix.lower() not in IMAGE_SUFFIXES:
        raise ConfigError(f"不支持的输入格式：{target.suffix}")
    return [str(target)]


def _header_crop(page_image: Image.Image, pageset: PageSet, out_dir: Path) -> Crop:
    """首页头部裁片：标题、速度在上方，拍号/调号/调弦印在第一个系统的谱号区里，
    所以裁片要一直盖到第一个系统的 TAB 带下沿，否则拍号读不到（NIGHT DANCER 实测）。"""
    page = pageset.pages[0]
    height = page_image.size[1]
    top = 0
    bottom = height
    if page.systems:
        bottom = min(height, int(round(page.systems[0].tabY1)) + 12)
    box = (0, top, int(page.width), bottom)
    if box[3] - box[1] < 8:
        box = (0, 0, int(page.width), min(height, 80))
    crop_dir = out_dir / "crops"
    crop_dir.mkdir(parents=True, exist_ok=True)
    path = crop_dir / "header.png"
    page_image.crop(box).save(path)
    return Crop(
        path=str(path),
        box=[float(v) for v in box],
        kind="sheet",
        px=(box[2] - box[0]) * (box[3] - box[1]),
        deg=float(page.deg),
        has_clef=True,
    )


def _keysig_crop(page_image: Image.Image, pageset: PageSet, out_dir: Path) -> Crop:
    """第一个系统开头那一小块：谱号、调号、拍号。调号的窄问题只喂这张图。"""
    page = pageset.pages[0]
    system = page.systems[0]
    deg = max(1.0, (system.y1 - system.y0) / 4.0)
    left = int(round(system.measures[0].x0)) if system.measures else 0
    width = int(round(max(150.0, 14.0 * deg)))
    right = min(page_image.size[0], left + width)
    top = max(0, int(round(system.y0 - 1.5 * deg)))
    bottom = min(page_image.size[1], int(round(system.y1 + 1.5 * deg)))
    box = (left, top, right, bottom)
    crop_dir = out_dir / "crops"
    crop_dir.mkdir(parents=True, exist_ok=True)
    path = crop_dir / "keysig.png"
    page_image.crop(box).save(path)
    return Crop(
        path=str(path),
        box=[float(v) for v in box],
        kind="sheet",
        px=(box[2] - box[0]) * (box[3] - box[1]),
        deg=float(deg),
        has_clef=True,
    )


def _budget_measure_count(tasks, skeleton) -> int:
    """预算分母（规范 V-09）：IR 小节数 = 显示小节 + 多小节休止展开后的条数。

    多小节休止的显示小节被 skip 出 tasks，只数 `task.measures` 会把分母算小、
    让宽谱面 + 多休止的曲子提前撞预算闸。
    """
    expanded_rest = sum(int(section.count) for section in skeleton.multiRest)
    return sum(len(task.measures) for task in tasks) + expanded_rest


def _attach_digit_geometry(tasks, pageset: PageSet, images: list[Image.Image]) -> None:
    """把每个裁片里 TAB 数字的弦号（几何线位置）挂到 hints 上，交给 L2 定弦。

    弦号是几何坐标，不是模型判的：模型只报数字原文与节奏（RD-13）。
    裁片 → 块坐标的换算下沉在 `score/locate/tab/digits.py`，字形链与这里共用同一份。
    """
    from .score.locate.tab.digits import crop_layout, scan_blocks_in_crop

    systems = {
        (page_number, system.id): (page, system)
        for page_number, page in enumerate(pageset.pages, start=1)
        for system in page.systems
    }
    for task in tasks:
        page_number = int(task.hints.get("page", 1))
        key = (page_number, int(task.hints.get("system", task.system)))
        if key not in systems:
            continue
        page, system = systems[key]
        array = np.asarray(Image.open(task.crop.path).convert("L"), dtype=np.float32)
        left, top, right, bottom = task.crop.box
        width = array.shape[1]
        try:
            layout = crop_layout(
                system,
                task.crop.box,
                image_width=width,
                has_strip=bool(task.hints.get("hasStrip")),
                strip_px=float(task.hints.get("stripPx", 0)),
            )
        except ValueError:
            continue
        blocks = scan_blocks_in_crop(array, layout, len(system.tabLines))
        per_measure: dict[int, list] = {box.index: [] for box in task.measures}
        for block in blocks:
            center = (block.left + block.right) / 2.0
            for box in task.measures:
                x0 = (box.x0 - left) / (right - left) * width
                x1 = (box.x1 - left) / (right - left) * width
                if x0 <= center < x1:
                    per_measure[box.index].append(
                        (block.left, {"string": int(block.string), "tied": bool(block.tied)})
                    )
                    break
        task.hints["digits"] = {
            index: [item for _, item in sorted(items)] for index, items in per_measure.items()
        }


def _tab_facts(tasks, pageset: PageSet, reads):
    """TAB 字形事实：中间流程在 score/tab/read.py，这里只负责打开裁片。

    返回 TabFacts | None；没有裁片/任务时返回 None（A8/A8b 不跑，行为与之前一致）。
    """
    if not tasks:
        return None
    from .score.tab.read import read_tab_facts

    systems = {
        (page_number, system.id): system
        for page_number, page in enumerate(pageset.pages, start=1)
        for system in page.systems
    }
    images = {}
    for task in tasks:
        path = Path(task.crop.path)
        if not path.exists():
            continue
        images[task.callId] = np.asarray(Image.open(path).convert("L"), dtype=np.float32)
    if not images:
        return None
    return read_tab_facts(tasks, systems, images, reads)



def _load_config(args) -> Config:
    name = "deepseek_flash" if args.provider == "stub" else args.provider
    return load_config(name)


def _make_provider(args, out_dir: Path):
    # provider 的能力来自 caps.py；配置只影响 L2 的并发/thinking 等策略，不传给 L1。
    replay = out_dir / "calls"
    return get_provider(
        args.provider, api_key=args.api_key,
        offline_dir=replay if args.provider == "stub" else None,
        record_dir=None if args.provider == "stub" else replay,
    )


def _write_json(path: Path, payload) -> None:
    temporary = path.with_name(path.name + ".tmp")
    temporary.write_text(json.dumps(payload, ensure_ascii=False, indent=1), encoding="utf-8")
    temporary.replace(path)


def _block(reporter: Reporter, out_dir: Path, stage: str, code: ErrorCode, message: str) -> int:
    """阻断：留下四样东西（阻断信息、run.log、events、产物），返回退出码（§7.1）。"""
    exit_code = 2
    if code is ErrorCode.E_INPUT_UNREADABLE or code is ErrorCode.E_NO_SYSTEM:
        exit_code = 1
    if code is ErrorCode.E_BUDGET_EXCEEDED:
        exit_code = 3
    (out_dir / "run.log").write_text(
        f"{datetime.now(timezone.utc).isoformat()} BLOCKED at {stage}: {code.value} {message}\n",
        encoding="utf-8",
    )
    reporter.emit(
        stage,
        "block",
        level="error",
        code=code.value,
        message=message,
        artifacts=[str(out_dir / "ir.json"), str(out_dir / "events.ndjson")],
        resumable=True,
    )
    reporter.emit(
        "run",
        "run.finished",
        level="error",
        status="blocked",
        stage=stage,
        exitCode=exit_code,
        code=code.value,
        message=message,
        outDir=str(out_dir),
    )
    return exit_code


def _budget_block(reporter: Reporter, out_dir: Path, message: str, stage: str = "read") -> int:
    return _block(reporter, out_dir, stage, ErrorCode.E_BUDGET_EXCEEDED, message)


def run_command(args) -> int:
    fmt = args.format
    if fmt == "auto":
        fmt = "human" if sys.stdout.isatty() else "ndjson"

    try:
        cfg = _load_config(args)
    except ConfigError as exc:
        print(f"配置错误：{exc}", file=sys.stderr)
        return 2

    song = args.song or Path(args.input).stem
    out_dir = Path(args.out) if args.out else Path("out") / song
    out_dir = out_dir.resolve()
    reporter = Reporter(out_dir, fmt)
    started = time.monotonic()
    stage_ms: dict[str, int] = {}
    # 成本预算的唯一单位（元/8 小节，谷价）；骨架调用也要计入（§7）。
    budget = Decimal(cfg.budget.cny_per_8measures)

    try:
        reporter.emit(
            "run", "run.started", input=args.input, class_=args.input_class, song=song,
            provider=cfg.provider.name, outDir=str(out_dir),
        )
        try:
            pages = _collect_pages(args.input)
        except ConfigError as exc:
            return _block(reporter, out_dir, "input", ErrorCode.E_INPUT_UNREADABLE, str(exc))

        stopped = False

        def stage_begin(name: str) -> float:
            reporter.emit("run", "stage.started", stage=name)
            return time.monotonic()

        def stage_end(name: str, start: float, **data) -> None:
            stage_ms[name] = int((time.monotonic() - start) * 1000)
            reporter.emit("run", "stage.finished", stage=name, durationMs=stage_ms[name], **data)

        # ---- input ----------------------------------------------------
        start = stage_begin("input")
        sha = _sha256(pages)
        _write_json(out_dir / "input.json", {
            "class": args.input_class, "kind": "image", "files": pages, "inputSha256": sha,
        })
        stage_end("input", start, files=len(pages))
        if args.until == "input":
            stopped = True

        # ---- locate ---------------------------------------------------
        if not stopped:
            start = stage_begin("locate")
            pageset_path = out_dir / "pageset.json"
            if args.resume and pageset_path.exists():
                pageset = PageSet.model_validate_json(pageset_path.read_text(encoding="utf-8"))
                images = [Image.open(page.path).convert("RGB") for page in pageset.pages]
                reporter.emit("locate", "locate.cached", file=str(pageset_path))
            else:
                pageset, images = locate_pages(pages, args.input_class)
                _write_json(pageset_path, json.loads(pageset.model_dump_json()))
            if not pageset.pages or not any(page.systems for page in pageset.pages):
                return _block(reporter, out_dir, "locate", ErrorCode.E_NO_SYSTEM, "没有找到任何合格系统")
            measures = sum(len(system.measures) for page in pageset.pages for system in page.systems)
            reporter.emit("locate", "locate.done", systems=sum(len(p.systems) for p in pageset.pages),
                          measures=measures, deg=pageset.degGlobal)
            stage_end("locate", start, systems=sum(len(p.systems) for p in pageset.pages))
            if args.until == "locate":
                stopped = True

        # ---- skeleton -------------------------------------------------
        # 骨架与调号的调用也花钱，usage 收集起来进预算闸（§7）。
        skeleton_cost = Decimal("0.0000")
        skeleton_usage: list[dict] = []
        skeleton = None
        if not stopped:
            start = stage_begin("skeleton")
            skeleton_path = out_dir / "skeleton.json"
            if args.resume and skeleton_path.exists() and "skeleton" not in args.force:
                from .kernel.contracts import Skeleton

                skeleton = Skeleton.model_validate_json(skeleton_path.read_text(encoding="utf-8"))
                reporter.emit("skeleton", "skeleton.cached", file=str(skeleton_path))
            else:
                provider = _make_provider(args, out_dir)
                header = _header_crop(images[0], pageset, out_dir)
                first_system = pageset.pages[0].systems[0]
                skeleton = read_skeleton(
                    header, provider, cfg, emit=reporter.emit,
                    hints={"page": 1, "stringCount": len(first_system.tabLines),
                           "callId": "skeleton", "title": song},
                    on_usage=skeleton_usage.append,
                )
                # 调号是骨架参数，必须定死：先用窄图专门问一次，再覆盖整页读出来的值。
                # 图像→调号的模型访问在 L2（measure.global_facts），事件仍由编排层发。
                key_crop = _keysig_crop(images[0], pageset, out_dir)
                key = None
                if Path(key_crop.path).exists():
                    reporter.emit("skeleton", "keysig.started", callId="keysig")
                    key, _key_error, key_usage = read_key_facts(key_crop, provider)
                    if key_usage:
                        skeleton_usage.append(key_usage)
                    reporter.emit("skeleton", "keysig.done", key=key)
                if key:
                    skeleton.keySignatures = [KeySignature(measure=1, key=key)]
                    skeleton.provenance.keySignatures = "read"
                    reporter.emit("skeleton", "skeleton.key_fixed", key=key)
                # 多小节休止在骨架阶段判完：每页一张"所有系统谱表带"的 contact sheet，
                # 由模型指出（页、行、行内显示小节、条数）；读小节时 score 直接跳过这些小节。
                structure_crops = build_page_crops(pageset, images, out_dir)
                if structure_crops:
                    reporter.emit("skeleton", "skeleton.structure.started", pages=len(structure_crops))
                    bars, structure_usages, structure_error = read_structure(
                        pageset, structure_crops, provider, emit=reporter.emit
                    )
                    skeleton_usage.extend(structure_usages)
                    apply_structure(skeleton, bars, pageset)
                    reporter.emit(
                        "skeleton", "skeleton.structure.done",
                        bars=len(skeleton.multiRest), error=structure_error,
                    )
                if hasattr(provider, "cost_cny"):
                    for usage in skeleton_usage:
                        call_cost = provider.cost_cny(usage)
                        if call_cost > budget:
                            return _budget_block(
                                reporter, out_dir,
                                f"骨架单次调用成本 {call_cost} 超过每 8 小节预算 {budget}",
                                stage="skeleton",
                            )
                        skeleton_cost += call_cost
                _write_json(skeleton_path, json.loads(skeleton.model_dump_json()))
            reporter.emit("skeleton", "skeleton.done", title=skeleton.title,
                          timeSignature=(skeleton.timeSignatures[0].beats if skeleton.timeSignatures else None))
            stage_end("skeleton", start)
            if args.until == "skeleton":
                stopped = True

        # ---- read -----------------------------------------------------
        results: list[MeasureResult] = []
        if not stopped:
            start = stage_begin("read")
            tasks = []
            skip_measures = {section.measure for section in skeleton.multiRest}
            for index, (page, image) in enumerate(zip(pageset.pages, images)):
                tasks.extend(plan(image, page.systems, out_dir / f"page{index + 1:02d}", cfg,
                                  page_index=index, skip_measures=skip_measures))
            if not tasks:
                return _block(reporter, out_dir, "read", ErrorCode.E_NO_SYSTEM, "裁切规划没有产出任务")
            # 把骨架里读到的拍号/调弦塞进每个任务的提示：模型知道这一小节该有几拍，
            # 也知道空弦音高（A2 之后才验得动）。
            from .score.verify.invariants import effective_ts

            for task in tasks:
                signature = effective_ts(skeleton.timeSignatures, task.measures[0].index)
                if signature is not None:
                    task.hints["timeSignature"] = f"{signature.beats}/{signature.beatType}"
                key = None
                for event in skeleton.keySignatures:
                    if event.measure <= task.measures[0].index:
                        key = event.key
                if key:
                    task.hints["keySignature"] = key
                task.hints["tuning"] = list(skeleton.tuning)
                task.hints["stringCount"] = len(skeleton.tuning)
            # 弦号由几何定：把 TAB 数字所在的线位置挂进 hints，模型不再报弦号（RD-13）。
            _attach_digit_geometry(tasks, pageset, images)
            provider = _make_provider(args, out_dir)
            # 预算分母按规范 V-09 = measureCount（IR 小节数 = 多小节休止展开后）。
            total_measures = _budget_measure_count(tasks, skeleton)
            # 骨架/调号已经花掉的钱先记进来，再累计读小节的成本。
            cumulative = skeleton_cost
            cached = 0
            pending = []
            for task in tasks:
                cache_path = out_dir / "measures" / f"{task.callId}.json"
                if args.resume and cache_path.exists() and "read" not in args.force:
                    results.append(MeasureResult.model_validate_json(cache_path.read_text(encoding="utf-8")))
                    cached += 1
                else:
                    pending.append(task)

            for task, result in zip(pending, read_systems(
                pending, provider, cfg, emit=reporter.emit
            )):
                (out_dir / "measures").mkdir(parents=True, exist_ok=True)
                (out_dir / "measures" / f"{task.callId}.json").write_text(
                    result.model_dump_json(indent=1), encoding="utf-8")
                if hasattr(provider, "cost_cny") and result.usage:
                    call_cost = provider.cost_cny(result.usage)
                    if call_cost > budget:
                        return _budget_block(
                            reporter, out_dir,
                            f"单次调用成本 {call_cost} 超过每 8 小节预算 {budget}",
                        )
                    cumulative += call_cost
                    allowed = budget * Decimal(max(1, (total_measures + 7) // 8))
                    if cumulative > allowed:
                        return _budget_block(
                            reporter, out_dir,
                            f"累计成本 {cumulative} 超过派生上限 {allowed}",
                        )
                results.append(result)

            if results and all(result.errorCode is not None for result in results):
                code = results[0].errorCode or ErrorCode.E_VLM_SCHEMA
                return _block(reporter, out_dir, "read", code, "所有调用都失败")
            reporter.emit("read", "read.done", calls=len(pending), cached=cached,
                          systems=len(pageset.pages))
            stage_end("read", start, calls=len(pending), cached=cached)
            if args.until == "read":
                stopped = True

        reads = [read for result in results for read in result.reads]
        # 骨架阶段判出的多小节休止：这些显示小节没送模型读，补成"休止 + 条数"的读数，
        # 装配层再按 AS-01 展开（score 直接跳过对应小节，RD-12）。
        if skeleton is not None:
            for section in skeleton.multiRest:
                if all(read.index != section.measure for read in reads):
                    reads.append(
                        MeasureRead(
                            index=section.measure,
                            beats=[],
                            unreadable=False,
                            multiRest=section.count,
                        )
                    )
        reads.sort(key=lambda read: read.index)
        if not stopped:
            # ---- verify ----------------------------------------------
            start = stage_begin("verify")
            tab = _tab_facts(tasks, pageset, reads)
            alarms = check_all(
                reads,
                skeleton,
                glyph_facts=tab.facts if tab is not None else None,
                digit_counts=tab.counts if tab is not None else None,
            )
            # 盲读复读：只对 TAB 可疑块 / A8b 块音数不符 / unreadable 的小节发起；
            # 复读裁片沿用原小节裁片（含谱号区），提示词不携带上一次读数（盲读）。
            reread_info = {"candidates": 0, "adopted": 0, "rejected": 0,
                           "calls": 0, "cached": 0}
            if tab is not None:
                from .score.tab.reread import candidate_measures, merge_reread

                candidates = candidate_measures(reads, tab, alarms)
                reread_info["candidates"] = len(candidates)
                task_by_measure: dict[int, MeasureTask] = {}
                for task in tasks:
                    for box in task.measures:
                        task_by_measure.setdefault(box.index, task)
                reread_tasks: list[MeasureTask] = []
                for measure_index in candidates:
                    base = task_by_measure.get(measure_index)
                    if base is None:
                        continue
                    box = next((item for item in base.measures if item.index == measure_index), None)
                    if box is None:
                        continue
                    hints = dict(base.hints)
                    # AD-01：复读可以带 claim/expected；这里用几何块数当期望音数，
                    # 强制模型别在密集 16 分/连音处漏报音符。
                    hints["expectedBlockCount"] = len(tab.blocks_by_measure.get(measure_index) or [])
                    reread_tasks.append(MeasureTask(
                        system=base.system,
                        measures=[box],
                        crop=base.crop.model_copy(update={"kind": "reread"}),
                        hints=hints,
                        callId=f"reread-{base.callId}",
                    ))
                reread_results: list[MeasureResult] = []
                pending_reread: list[MeasureTask] = []
                for task in reread_tasks:
                    cache_path = out_dir / "reread" / f"{task.callId}.json"
                    if args.resume and cache_path.exists():
                        reread_results.append(
                            MeasureResult.model_validate_json(cache_path.read_text(encoding="utf-8"))
                        )
                        reread_info["cached"] += 1
                    else:
                        pending_reread.append(task)
                measure_by_call = {
                    task.callId: task.measures[0].index for task in reread_tasks
                }
                if pending_reread:
                    def emit_reread(stage_name, event_name, **data):
                        if event_name == "read.call.started":
                            call_id = data.get("callId")
                            reporter.emit("reread", "reread.started",
                                          alarmId=f"tab:{measure_by_call.get(call_id)}",
                                          callId=call_id)

                    for task, result in zip(
                        pending_reread,
                        read_systems(pending_reread, provider, cfg, emit=emit_reread),
                    ):
                        (out_dir / "reread").mkdir(parents=True, exist_ok=True)
                        (out_dir / "reread" / f"{task.callId}.json").write_text(
                            result.model_dump_json(indent=1), encoding="utf-8")
                        if hasattr(provider, "cost_cny") and result.usage:
                            call_cost = provider.cost_cny(result.usage)
                            if call_cost > budget:
                                return _budget_block(
                                    reporter, out_dir,
                                    f"单次复读成本 {call_cost} 超过每 8 小节预算 {budget}",
                                )
                            cumulative += call_cost
                            allowed = budget * Decimal(max(1, (total_measures + 7) // 8))
                            if cumulative > allowed:
                                return _budget_block(
                                    reporter, out_dir,
                                    f"累计成本 {cumulative} 超过派生上限 {allowed}",
                                )
                        reread_results.append(result)
                reread_info["calls"] = len(pending_reread)
                candidate_reads = {
                    result.reads[0].index: result.reads[0]
                    for result in reread_results
                    if result.reads
                }
                reads, adopted, rejected = merge_reread(reads, candidate_reads, tab)
                reread_info["adopted"] = len(adopted)
                reread_info["rejected"] = len(rejected)
                base_call_by_measure = {task.measures[0].index: task.callId for task in tasks}
                for measure_index in candidates:
                    reporter.emit("reread", "reread.finished",
                                  alarmId=f"tab:{measure_index}",
                                  callId=f"reread-{base_call_by_measure.get(measure_index)}",
                                  changed=measure_index in adopted)
                if adopted:
                    tab = _tab_facts(tasks, pageset, reads)
                    alarms = check_all(
                        reads,
                        skeleton,
                        glyph_facts=tab.facts if tab is not None else None,
                        digit_counts=tab.counts if tab is not None else None,
                    )
            _write_json(out_dir / "judgements.json",
                        {"alarms": [alarm.as_dict() for alarm in alarms],
                         "tabSuspects": tab.suspects if tab is not None else [],
                         "reread": reread_info})
            reporter.emit("verify", "verify.done", alarms=len(alarms),
                          rereadAdopted=reread_info["adopted"])
            stage_end("verify", start, alarms=len(alarms))

            # TAB 值以机器读为准：A8/A8b 已在上面用模型 digit 算完证据；装配前用
            # 机器模板值覆盖 fret/digit/pitch（abstain/闷音/块数不符时保留模型值）。
            if tab is not None:
                from .score.tab.read import apply_machine_values

                reads = apply_machine_values(reads, tab, skeleton.tuning)

            # ---- assemble --------------------------------------------
            start = stage_begin("assemble")
            source = Source(**{"class": args.input_class}, kind="image", files=pages,
                             inputSha256=sha)
            # 模型名以 provider 的能力声明为准（caps 是唯一真相；配置里不再重复）。
            meta = Meta(provider=cfg.provider.name, model=provider.caps.model,
                        promptVersion="p0", schemaVersion="3.0",
                        generatedAt=datetime.now(timezone.utc))
            ir = assemble(reads, skeleton, alarms, source=source, meta=meta,
                          class_=args.input_class)
            reporter.emit("assemble", "assemble.done", measures=len(ir.measures))
            stage_end("assemble", start, measures=len(ir.measures))
            if args.until == "assemble":
                stopped = True

        if not stopped:
            # ---- write ------------------------------------------------
            start = stage_begin("write")
            writer = get_writer("gp5")
            gp5_path = out_dir / f"{song}.gp5"
            try:
                report = writer.write(ir, str(gp5_path))
            except WriterError as exc:
                return _block(reporter, out_dir, "write", exc.code,
                              f"{exc}: {'; '.join(exc.details[:5])}")
            reporter.emit("write", "build.written", path=str(gp5_path), bytes=report.bytes,
                          roundtrip=report.roundtrip)
            stage_end("write", start, bytes=report.bytes)
            if args.until == "write":
                stopped = True

        if not stopped:
            # ---- audit ------------------------------------------------
            start = stage_begin("audit")
            audit_result = audit(gp5_path)
            passed = audit_passed(audit_result)
            reporter.emit("audit", "audit.result", **audit_result)
            stage_end("audit", start)
            if audit_result.get("available") and not passed:
                return _block(reporter, out_dir, "audit", ErrorCode.E_AUDIT,
                              f"审计未通过：{audit_result}")
            ir = ir.model_copy(update={
                "build": Build(
                    gp5=str(gp5_path),
                    roundtrip="OK",
                    audit=Audit(
                        pitchMismatch=int(audit_result.get("pitchMismatch", 0)),
                        barErrors=int(audit_result.get("barErrors", 0)),
                    ),
                )
            })
            ir.to_json(out_dir / "ir.json")
            _write_json(out_dir / "metrics.json", {
                "stagesMs": stage_ms,
                "measures": len(ir.measures),
                "calls": sum(1 for r in results if r.errorCode is None),
                "alarms": len([alarm for alarm in alarms]) if "alarms" in locals() else 0,
                "audit": {k: audit_result.get(k) for k in ("available", "pitchMismatch", "barErrors")},
            })

        reporter.emit(
            "run", "run.finished", status="stopped" if stopped else "ok", exitCode=0,
            durationMs=int((time.monotonic() - started) * 1000), outDir=str(out_dir),
        )
        return 0
    except KeyboardInterrupt:
        (out_dir / "run.log").write_text("interrupted by user\n", encoding="utf-8")
        reporter.emit("run", "run.finished", level="warn", status="interrupted", exitCode=130,
                      durationMs=int((time.monotonic() - started) * 1000))
        return 130
    finally:
        reporter.close()


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="aiaomr", description="贝斯谱图片 → gp5")
    sub = parser.add_subparsers(dest="command", required=True)
    run = sub.add_parser("run", help="跑完整流程")
    run.add_argument("--input", required=True, help="图片或图片目录")
    run.add_argument("--class", dest="input_class", type=int, default=3, choices=(1, 3, 5, 6))
    run.add_argument("--song", default=None, help="曲名（默认取文件名）")
    run.add_argument("--out", default=None, help="输出目录（默认 out/<song>）")
    run.add_argument("--provider", default="deepseek_flash")
    run.add_argument("--api-key", default=None, help="仅测试用；正常从 DEEPSEEK_API_KEY 读")
    run.add_argument("--format", default="auto", choices=("auto", "human", "ndjson"))
    run.add_argument("--until", default="audit", choices=STAGES)
    run.add_argument("--resume", action="store_true", help="复用已有中间产物，已付钱的调用不重复付")
    run.add_argument("--force", nargs="*", default=[], help="强制重跑某几个阶段")
    run.add_argument("-v", "--verbose", action="count", default=0)
    run.add_argument("--quiet", action="store_true")
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.command == "run":
        return run_command(args)
    parser.error(f"未知命令：{args.command}")
    return 2


if __name__ == "__main__":
    sys.exit(main())
