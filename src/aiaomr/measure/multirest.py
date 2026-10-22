"""多小节休止的单独读取（规格 §2.4 RD-12）。

系统裁片按 RD-11 只外拓 2 格，而休止计数数字（"8"/"16"）画在谱表上方 4–8 格，
所以它不在系统裁片里。这里在 measure 层单独处理，不去动系统裁片：

1. 几何找多小节休止条（画在五线谱中线上的粗横线）；
2. 每个条出一行：左边拼该系统的谱号/调号引用条（满足 RD-04 的"必须含完整谱号区"），
   右边是休止条局部裁片，上沿 9 格（把计数数字包进来）；
3. 所有行合成一张 contact sheet，只问一次"从上到下分别几小节"；
4. 计数写回 `MeasureRead.multiRest`，由装配层展开成 N 个休止小节（AS-01）。

本模块属于 L2：可以调 providers，不碰 L3。
"""

from __future__ import annotations

import json
import math
from dataclasses import dataclass
from pathlib import Path

import numpy as np
from PIL import Image

from ..kernel.config import Config
from ..kernel.contracts import Crop, MeasureTask, PageSet
from ..kernel.errors import ErrorCode
from ..providers.base import ImageInput, ProviderError, VisionProvider, VisionRequest
from .read import max_tokens_for

# 休止计数数字画在谱表上方 4–8 格；这一张局部裁片的上沿统一外拓 9 格。
_MULTIREST_PAD_DEG = 9.0
# 休止条：谱线本身只有 1–3 px，粗条厚度至少 0.15 格。
_MULTIREST_MIN_THICKNESS_DEG = 0.15
# contact sheet 的目标像素数：太大模型看不清，太小会糊；与系统裁片同一量级但更小。
_CONTACT_TARGET_MP = 1.2
_MAX_REPAIR_CHARS = 500
_MAX_ATTEMPTS = 2
_PROMPT_PATH = Path(__file__).parent / "prompts" / "multirest.md"


@dataclass(frozen=True)
class RestBar:
    """一条多小节休止条：页面坐标 + 它属于哪个小节。"""

    page_index: int
    system_id: int
    measure_index: int
    x0: int
    x1: int
    top: int
    bottom: int
    header_x0: int
    header_x1: int
    deg: float


def _is_rest_bar(page: np.ndarray, y0: int, y1: int, x0: int, x1: int, deg: float) -> bool:
    """这一小节里有没有多小节休止条：中线上一条比谱线厚的横线。"""
    if x1 - x0 < 8 or y1 - y0 < 4:
        return False
    region = page[y0:y1, x0:x1]
    low, high = float(region.min()), float(region.max())
    if high - low < 30:
        return False
    dark = region < (low + high) / 2.0
    coverage = dark.mean(axis=1)
    min_thickness = max(4, int(round(_MULTIREST_MIN_THICKNESS_DEG * deg)))
    middle = (y0 + y1) / 2.0
    start = None
    for row, value in enumerate(list(coverage) + [0.0]):
        if value > 0.50:
            start = row if start is None else start
            continue
        if start is None:
            continue
        thickness = row - start
        if thickness >= min_thickness:
            center = y0 + start + thickness / 2.0
            across = dark[start:row].any(axis=0).mean()
            # 真休止条画在中线上（实测 |center-middle| ≤0.03 deg）；符杠/连梁是偏的
            # （六兆年实测 0.48 deg），用这条把符杠挡掉。
            if abs(center - middle) <= 0.15 * deg and across >= 0.55:
                return True
        start = None
    return False


def _tab_empty(page: np.ndarray, system, x0: int, x1: int) -> bool:
    """这一小节的 TAB 带里有没有“音符内容”（数字等）。

    真正的多小节休止条在 TAB 带里只有几条弦线，没有数字/符干；有音符的小节一定在
    TAB 带里留下墨迹。只靠“粗横线”会把符杠/连梁误判成休止条（六兆年实测中过招），
    所以必须再加这一条。谱号区（header 左端）不算内容。
    """
    top = max(0, int(round(system.tabY0)))
    bottom = min(page.shape[0], int(round(system.tabY1)))
    left = max(x0, int(round(system.headerX1)))
    if left >= x1 - 8:
        # 谱号引用条盖过了整个小节（合成页/极端排版）：退化成整小节检查。
        left = x0
    if bottom - top < 4 or x1 - left < 8:
        return False
    region = page[top:bottom, left:x1]
    low, high = float(region.min()), float(region.max())
    if high - low < 30:
        return True
    dark = region < (low + high) / 2.0
    for line in system.tabLines:
        row = int(round(line)) - top
        dark[max(0, row - 3) : min(dark.shape[0], row + 4), :] = False
    dark[:, :3] = False
    dark[:, -3:] = False
    return dark.mean() < 0.01


def find_rest_bars(pageset: PageSet, images: list[Image.Image]) -> list[RestBar]:
    """按页/系统/小节扫一遍，返回所有多小节休止条（页面坐标）。"""
    bars: list[RestBar] = []
    for page_index, (page, image) in enumerate(zip(pageset.pages, images)):
        array = np.asarray(image.convert("L"))
        for system in page.systems:
            deg = (system.y1 - system.y0) / 4.0
            y0 = max(0, int(round(system.y0)))
            y1 = min(array.shape[0], int(round(system.y1)))
            top = max(0, int(round(system.y0 - _MULTIREST_PAD_DEG * deg)))
            bottom = min(array.shape[0], int(round(system.y1 + 1.0 * deg)))
            for box in system.measures:
                x0 = max(0, int(round(box.x0)))
                x1 = min(array.shape[1], int(round(box.x1)))
                if not _is_rest_bar(array, y0, y1, x0, x1, deg):
                    continue
                if not _tab_empty(array, system, x0, x1):
                    continue
                bars.append(
                    RestBar(
                        page_index=page_index,
                        system_id=system.id,
                        measure_index=box.index,
                        x0=x0,
                        x1=x1,
                        top=top,
                        bottom=bottom,
                        header_x0=max(0, int(round(system.headerX0))),
                        header_x1=min(array.shape[1], int(round(system.headerX1))),
                        deg=deg,
                    )
                )
    return bars


def build_task(
    bars: list[RestBar],
    images: list[Image.Image],
    out_dir: str | Path,
) -> MeasureTask:
    """把所有休止条拼成一张 contact sheet 裁片，返回一次读取任务。"""
    if not bars:
        raise ValueError("没有多小节休止条，不能建任务")
    rows: list[Image.Image] = []
    for bar in bars:
        image = images[bar.page_index]
        header = image.crop((bar.header_x0, bar.top, bar.header_x1, bar.bottom))
        main = image.crop((bar.x0, bar.top, bar.x1, bar.bottom))
        gap = max(6, int(round(0.4 * bar.deg)))
        row = Image.new("RGB", (header.width + gap + main.width, max(header.height, main.height)), "white")
        row.paste(header.convert("RGB"), (0, 0))
        row.paste(main.convert("RGB"), (header.width + gap, 0))
        rows.append(row)

    separator = 6
    width = max(row.width for row in rows)
    height = sum(row.height for row in rows) + separator * (len(rows) - 1)
    canvas = Image.new("RGB", (width, height), "white")
    offset = 0
    for index, row in enumerate(rows):
        canvas.paste(row, (0, offset))
        offset += row.height
        if index + 1 < len(rows):
            canvas.paste(Image.new("RGB", (width, separator), "black"), (0, offset))
            offset += separator

    pixels = canvas.width * canvas.height
    scale = 1.0
    if pixels > _CONTACT_TARGET_MP * 1e6:
        scale = math.sqrt(_CONTACT_TARGET_MP * 1e6 / pixels)
        canvas = canvas.resize(
            (max(1, int(round(canvas.width * scale))), max(1, int(round(canvas.height * scale)))),
            Image.LANCZOS,
        )
    crop_dir = Path(out_dir) / "crops"
    crop_dir.mkdir(parents=True, exist_ok=True)
    path = crop_dir / "multirest.png"
    canvas.save(path)

    deg = float(np.median([bar.deg for bar in bars])) * scale
    box = [
        float(min(bar.x0 for bar in bars)),
        float(min(bar.top for bar in bars)),
        float(max(bar.x1 for bar in bars)),
        float(max(bar.bottom for bar in bars)),
    ]
    crop = Crop(
        path=str(path),
        box=box,
        kind="reread",
        px=int(canvas.width * canvas.height),
        deg=deg,
        has_clef=True,
    )
    return MeasureTask(
        system=bars[0].system_id,
        measures=[],
        crop=crop,
        hints={
            "multiRestBars": [bar.measure_index for bar in bars],
            "rows": len(bars),
            "systems": [bar.system_id for bar in bars],
        },
        callId="multirest",
    )


def load_prompt(version: str = "p0") -> str:
    """稳定前缀（逐字节不变，为了命中缓存）。"""
    return _PROMPT_PATH.read_text(encoding="utf-8").replace("{{promptVersion}}", version)


def _parse_counts(content: str, bar_indices: list[int]) -> dict[int, int]:
    """严格解析 {"counts": [...]}；长度、类型、范围不对都抛 ValueError。"""
    try:
        payload = json.loads(content)
    except json.JSONDecodeError as exc:
        raise ValueError(f"不是合法 json：{exc.msg}") from exc
    if not isinstance(payload, dict) or not isinstance(payload.get("counts"), list):
        raise ValueError("缺少 counts 列表")
    counts = payload["counts"]
    if len(counts) != len(bar_indices):
        raise ValueError(f"计数个数不对：要 {len(bar_indices)}，给 {len(counts)}")
    result: dict[int, int] = {}
    for measure_index, value in zip(bar_indices, counts):
        if value is None:
            continue
        if isinstance(value, bool) or not isinstance(value, int):
            raise ValueError(f"计数必须是整数或 null，给 {value!r}")
        if not 1 <= value <= 999:
            raise ValueError(f"计数越界：{value}")
        result[measure_index] = value
    return result


def read_multirests(
    task: MeasureTask,
    provider: VisionProvider,
    cfg: Config,
) -> tuple[dict[int, int], dict | None, ErrorCode | None]:
    """一次窄问题读一组多小节休止条的计数，返回 {measure_index: count}。"""
    bar_indices = list(task.hints.get("multiRestBars") or [])
    if not bar_indices:
        return {}, None, None
    path = Path(task.crop.path)
    if not path.exists():
        return {}, None, ErrorCode.E_VLM_SCHEMA
    image = ImageInput(path.read_bytes(), "image/png")
    suffix = f"图里从上到下是 {len(bar_indices)} 个多小节休止条，请按顺序返回各自的计数。"
    attempts = 0
    last_error = ""
    usage = None
    while attempts < _MAX_ATTEMPTS:
        attempts += 1
        request = VisionRequest(
            call_id=task.callId,
            prompt_prefix=load_prompt(),
            prompt_suffix=suffix,
            images=(image,),
            max_tokens=max_tokens_for(cfg.provider.max_tokens_rule, len(bar_indices)),
            thinking=bool(cfg.provider.thinking),
        )
        try:
            response = provider.read(request)
        except ProviderError as exc:
            return {}, None, exc.code
        usage = response.usage
        try:
            return _parse_counts(response.content, bar_indices), usage, None
        except ValueError as exc:
            last_error = str(exc)[:_MAX_REPAIR_CHARS]
            suffix = (
                f"图里从上到下是 {len(bar_indices)} 个多小节休止条，请按顺序返回各自的计数。"
                f" The previous reply failed validation: {last_error}"
            )
    del last_error
    return {}, usage, ErrorCode.E_VLM_SCHEMA
