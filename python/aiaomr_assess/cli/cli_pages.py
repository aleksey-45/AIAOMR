"""purify 页语义/frame_order 门与 check_purify（从 cli.py 拆出）。"""
from __future__ import annotations

import re
from pathlib import Path
from typing import Any

from ..core.values import read_json_dict as read_json
from .cli_run import STUB_PROVIDER, assess_stub_dir
from .cli_units import Unit

# 只记录、不参与单元 pass/formal 失败门判定的 informational checks。
INFORMATIONAL_CHECKS = ("recognition_auto_checked",)

PAGE_SOURCE_RE = re.compile(r"frame_(\d+)(?:\.\.frame_(\d+))?")


PAGE_ID_RE = re.compile(r"page_(\d+)(?:\.\w+)?")


def parse_page_source_frames(source_id: str) -> list[int] | None:
    """把 source_id 解析成帧号列表：frame_003 / frame_000..frame_003 / frame_002+frame_001。"""
    text = str(source_id or "").strip()
    if not text:
        return None
    frames: list[int] = []
    for part in text.split("+"):
        match = PAGE_SOURCE_RE.fullmatch(part.strip())
        if match is None:
            return None
        start = int(match.group(1))
        end = int(match.group(2)) if match.group(2) is not None else start
        if end < start:
            return None
        frames.extend(range(start, end + 1))
    return frames


def page_semantics_checks(unit: Unit, report: dict[str, Any] | None) -> dict[str, Any]:
    """purify 页语义硬门：页数/每页 sources/页序/page_001 是否与输入帧序一致。

    模式：
    - `scan_pages`：P 扫描，页数=输入图数且 page id 连续（page_001..）；
    - `preserve_input_pages`：manifest 显式 `preserve_input_pages: true` +
      `stitch_domain: ordered_sequence`（新前端有序图片）；每页 sources 必须唯一（单帧超高切页
      允许同帧多页）、页序=输入帧序、page_001 只含 frame 0；内容被相邻帧完全覆盖的冗余帧
      （系统带拼接后不产页）计入 `report.dropped_frames`，页数+冗余帧>=输入帧数；
    - `ordered_scroll`（默认有序 V 旧滚动语料）：允许页含多帧/重叠帧（拼接语义），但要求
      page_001 从 frame 0 开始、各页首帧非降序、帧号在输入范围内；
    - `video_row`：行模式页由印刷小节号重排，不要求页序=输入帧序，只校验帧号来源可解析且在范围。
    混合 sources 在 `preserve_input_pages` 模式直接 fail；legacy/row 模式允许并记录。
    """
    pages = list((report or {}).get("pages") or [])
    checks: dict[str, Any] = {}
    failures: list[str] = []
    inputs = len(unit.images)
    domain = unit.manifest.get("stitch_domain")
    preserve = bool(unit.manifest.get("preserve_input_pages", False))
    if unit.cls in {"P"} or domain == "scan":
        mode = "scan_pages"
    elif domain == "video_row":
        mode = "video_row"
    elif domain == "ordered_sequence" and preserve:
        mode = "preserve_input_pages"
    else:
        mode = "ordered_scroll"
    checks["page_semantics_mode"] = mode
    checks["page_count"] = len(pages)
    checks["page_count_expected"] = inputs

    page_sources: list[dict[str, Any]] = []
    parsed: list[list[int] | None] = []
    for index, page in enumerate(pages):
        source_id = str(page.get("source_id") or "")
        raw_frames = page.get("source_frames")
        frames: list[int] | None = None
        if isinstance(raw_frames, list) and raw_frames:
            try:
                candidate = [int(frame) for frame in raw_frames]
            except (TypeError, ValueError):
                candidate = []
            if candidate and all(frame >= 0 for frame in candidate):
                frames = candidate
        if frames is None:
            frames = parse_page_source_frames(source_id)
        parsed.append(frames)
        page_sources.append(
            {"page": index, "source_id": source_id, "frames": frames,
             "source_frames": raw_frames if isinstance(raw_frames, list) else None})
    checks["page_sources"] = page_sources

    if mode == "scan_pages":
        page_ids: list[int | None] = []
        for page in pages:
            match = PAGE_ID_RE.fullmatch(str(page.get("source_id") or ""))
            page_ids.append(int(match.group(1)) if match is not None else None)
        checks["page_ids_sequential"] = page_ids == list(range(1, len(pages) + 1))
        checks["page_count_matches_inputs"] = len(pages) == inputs
        if not checks["page_ids_sequential"]:
            failures.append(f"scan page id 非连续: {page_ids}")
        if not checks["page_count_matches_inputs"]:
            failures.append(f"scan 页数 {len(pages)} != 输入图数 {inputs}")
    elif mode == "video_row":
        checks["page_sources_parsed"] = bool(pages) and all(
            frames is not None for frames in parsed)
        checks["page_frames_in_range"] = all(
            0 <= frame < inputs for frames in parsed if frames for frame in frames)
        if not checks["page_sources_parsed"]:
            failures.append("video_row 页 source_id 无法解析为 frame 来源")
        if not checks["page_frames_in_range"]:
            failures.append("video_row 页包含越界 frame 号")
    elif mode == "preserve_input_pages":
        # 冗余帧（内容被相邻帧完全覆盖、系统带拼接后不产页）由 report.dropped_frames 计数：
        # 页数 + 冗余帧 >= 输入帧数，且页帧集合 + 冗余帧数 == 输入帧数。
        dropped_frames = int((report or {}).get("dropped_frames") or 0)
        checks["dropped_frames"] = dropped_frames
        checks["page_sources_parsed"] = bool(pages) and all(
            frames is not None for frames in parsed)
        checks["page_sources_unique"] = all(
            len(set(frames)) == 1 for frames in parsed if frames is not None)
        first_frames = [frames[0] for frames in parsed if frames]
        unique_frames = sorted({frame for frames in parsed if frames for frame in frames})
        checks["page_001_starts_frame_000"] = bool(first_frames) and first_frames[0] == 0
        checks["page_order_matches_input"] = (
            bool(first_frames) and first_frames == sorted(first_frames)
            and all(0 <= frame < inputs for frames in parsed if frames for frame in frames))
        checks["page_frames_complete"] = len(unique_frames) + dropped_frames == inputs
        checks["page_count_matches_inputs"] = len(pages) + dropped_frames >= inputs
        if not checks["page_sources_parsed"]:
            failures.append("preserve 模式页 source_id 无法解析为 frame 来源")
        if not checks["page_sources_unique"]:
            failures.append("preserve 模式页混入多个 frame（sources 不唯一）")
        if not checks["page_001_starts_frame_000"]:
            failures.append("preserve 模式 page_001 不是从 frame 0 开始")
        if not checks["page_order_matches_input"]:
            failures.append("preserve 模式页序 != 输入帧序")
        if not checks["page_frames_complete"]:
            failures.append(
                f"preserve 模式页帧{dropped_frames}个冗余帧未覆盖全部输入帧")
        if not checks["page_count_matches_inputs"]:
            failures.append(
                f"preserve 模式页数 {len(pages)} + 冗余帧 {dropped_frames} < 输入帧数 {inputs}")
    else:  # ordered_scroll（旧滚动/有序视频语料；混合/重排 sources 是拼接预期）
        checks["page_sources_parsed"] = bool(pages) and all(
            frames is not None for frames in parsed)
        first_frames = [frames[0] for frames in parsed if frames]
        checks["page_001_starts_frame_000"] = bool(first_frames) and first_frames[0] == 0
        checks["page_frames_in_range"] = all(
            0 <= frame < inputs for frames in parsed if frames for frame in frames)
        # 旧滚动语料页序按拼接/去重重排，不强制单调；只记录（严格单调留给 preserve 模式）。
        checks["page_order_monotonic"] = (
            bool(first_frames) and first_frames == sorted(first_frames))
        checks["page_sources_mixed_allowed"] = True
        # page_001 不能把整首视频帧都塞进来（拼贴错误）；旧滚动首页只应覆盖开头一段
        page0 = parsed[0] if parsed else []
        page0_distinct = sorted(set(page0)) if page0 else []
        if page0_distinct and inputs > 1:
            span = (page0_distinct[-1] - page0_distinct[0] + 1) / float(inputs)
            checks["page_001_span_ratio"] = round(span, 4)
            checks["page_001_span_ok"] = span <= 0.75
            checks["page_001_not_whole_video"] = len(page0_distinct) < inputs
        else:
            checks["page_001_span_ratio"] = 0.0
            checks["page_001_span_ok"] = True
            checks["page_001_not_whole_video"] = True
        if not checks["page_sources_parsed"]:
            failures.append("ordered 页 source_id 无法解析为 frame 来源")
        if not checks["page_001_starts_frame_000"]:
            failures.append("page_001 不是从 frame 0 开始（拼贴/页序错误）")
        if not checks["page_frames_in_range"]:
            failures.append("ordered 页包含越界 frame 号")
        if not checks["page_001_span_ok"]:
            failures.append("page_001 覆盖跨度过大（拼贴错误：首页包含后半段/整体帧）")
    checks["page_gate_failures"] = failures
    checks["page_gate_ok"] = not failures
    return checks


def frame_order_checks(unit: Unit) -> dict[str, Any]:
    """frame_order 从“声明”改为可验证语义：声明 top_to_bottom/bottom_to_top 时，
    assessment 按 manifest.images 顺序传 CLI；要求文件名排序与声明方向一致，或显式
    `frame_order_source: manifest`（图像内容 assessment 看不到）。
    """
    checks: dict[str, Any] = {}
    declared = unit.manifest.get("frame_order")
    source = unit.manifest.get("frame_order_source")
    names = [image.name for image in unit.images]
    ascending = names == sorted(names)
    descending = names == sorted(names, reverse=True)
    multi = len(unit.images) > 1
    if unit.cls not in {"V", "S"}:
        # P 扫描多页是独立页，不依赖跨图帧序；frame_order 不适用。
        checks["frame_order_declared"] = True
        checks["frame_order_semantic"] = True
        checks["frame_order_effective"] = "manifest"
        checks["frame_order_files_ascending"] = ascending
        checks["frame_order_gate_ok"] = True
        return checks
    if declared == "top_to_bottom":
        checks["frame_order_declared"] = True
        checks["frame_order_semantic"] = ascending or source == "manifest"
    elif declared == "bottom_to_top":
        checks["frame_order_declared"] = True
        checks["frame_order_semantic"] = descending or source == "manifest"
    else:
        checks["frame_order_declared"] = not multi
        checks["frame_order_semantic"] = not multi
    checks["frame_order_effective"] = "manifest"
    checks["frame_order_files_ascending"] = ascending
    checks["frame_order_gate_ok"] = bool(
        checks["frame_order_declared"] and checks["frame_order_semantic"])
    return checks


def _page_checks_failed(checks: dict[str, Any]) -> bool:
    # class_match 是 P0-12 的真实 recognition 门：auto+stub 下 class 错/fallback 必须 fail
    # （env 未设置时 class-hint 仍恒匹配，不改旧行为）；page/frame_order 门保持不变。
    return checks.get("page_gate_ok") is False \
        or checks.get("frame_order_gate_ok") is False \
        or checks.get("class_match") is False


def check_purify(unit: Unit, out_dir: Path, review_dir: Path) -> dict[str, Any]:
    checks: dict[str, Any] = {}
    recognition_dir = out_dir / "dump" / "recognition"
    profiles: list[dict[str, Any]] = []
    if recognition_dir.is_dir():
        profiles = [read_json(p) or {} for p in sorted(recognition_dir.glob("*.profile.json"))]
    auto_stub = assess_stub_dir() is not None
    provider_counts: dict[str, int] = {}
    for profile in profiles:
        provider = str(profile.get("provider") or "")
        provider_counts[provider] = provider_counts.get(provider, 0) + 1
    checks["profile_count_ok"] = len(profiles) == len(unit.images)
    checks["recognition_auto_checked"] = auto_stub
    checks["recognition_providers"] = [
        {"provider": name, "count": provider_counts[name]} for name in sorted(provider_counts)]
    # P0-12：设置 env 时 recognition 走 auto+stub 回放，class 必须由 stub 响应真实给出
    # （profile.provider=stub）；class-hint/fallback 都不算真实 recognition 覆盖。
    # 未设置 env 时维持旧 class-hint 语义（只核对 class），但 recognition_auto_checked=false
    # 明示本次没有覆盖 recognition 自动路径。
    if auto_stub:
        checks["class_match"] = bool(profiles) and all(
            profile.get("class") == unit.cls and profile.get("provider") == STUB_PROVIDER
            for profile in profiles)
    else:
        checks["class_match"] = bool(profiles) and all(
            profile.get("class") == unit.cls for profile in profiles)

    render = read_json(out_dir / "dump" / "purify" / "report.json")
    pages = (render or {}).get("pages", [])
    checks["purify_report_present"] = render is not None
    checks["pages_present"] = len(pages) >= 1
    # 页语义硬门（task-69）：按 manifest 的 stitch_domain/preserve_input_pages 决定口径；
    # page_001 拼贴/页序错误直接 fail，不能靠 V/S 特例混过 9/9。
    checks.update(page_semantics_checks(unit, render))
    checks.update(frame_order_checks(unit))
    # 净化页已按内容框裁白边（页面坐标即内容区，dump 不再有 content 字段），
    # 这里只核对页面尺寸与 mask 尺寸一致。
    page_size_ok = all(
        (page.get("width") or 0) > 0 and (page.get("height") or 0) > 0 for page in pages)
    mask_ok = True
    for page in pages:
        mask = page.get("mask") or {}
        if mask.get("width") != page.get("width") or mask.get("height") != page.get("height"):
            mask_ok = False
    checks["page_size_valid"] = page_size_ok
    checks["mask_size_matches"] = mask_ok
    json_dir = review_dir / "json"
    checks["review_recognition"] = any(json_dir.glob("page_*.profile.json"))
    # review 只输出 --until 停下的最后一个环节：该环节的页级合成图 + 同名 annotations JSON，
    # 中间环节不写图也不写 JSON（后阶段图已叠加前阶段内容）。
    stage_review_ok = any(
        list(review_dir.glob(f"page_*.{stage}.review.png"))
        and (json_dir / f"annotations.{stage}.review.json").is_file()
        for stage in ("purify", "skeleton", "staff", "measure"))
    checks["review_purify"] = stage_review_ok
    checks["review_no_mask_png"] = not any(review_dir.glob("page_*.mask.png"))
    checks["review_no_before_after"] = (
        not any(review_dir.glob("page_*.before.png"))
        and not any(review_dir.glob("page_*.after.png"))
    )
    return {"profiles": profiles, "report": render, "checks": checks}
