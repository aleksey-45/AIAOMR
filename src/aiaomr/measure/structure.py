"""结构读取（L2，规格 §2.2 / RD-12）：在骨架阶段判出多小节休止。

系统裁片按 RD-11 只外拓 2 格，谱表上方的休止计数不在里面；这里在骨架阶段单独看
"每页所有系统的谱表带"（每行带谱号引用条，满足 RD-04），让模型直接判：

- 一页一行一个系统，行内是若干显示小节；
- 模型返回每条多小节休止的（行号、行内第几个显示小节、条数）。

本模块只负责"图像 → 结构化事实"（prompt、严格 json、pydantic）；行号/小节号到全局
小节号的映射属于 L3 骨架策略（`score/skeleton/read.py::apply_structure`）。
"""

from __future__ import annotations

import json
import math
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image
from pydantic import BaseModel, ConfigDict, Field, ValidationError

from ..kernel.config import Config
from ..kernel.contracts import Crop, PageSet
from ..kernel.ir import SCHEMA_VERSION
from ..providers.base import ImageInput, ProviderError, VisionRequest, VisionProvider
from . import prompt_registry

_PROMPT_PATH = Path(__file__).parent / "prompts" / "structure.md"
_TOP_PAD_DEG = 9.0
_BOTTOM_PAD_DEG = 1.0
_TARGET_MP = 1.2
#: 结构读取的输出上限（固定常量，规格 §5.2）：每页最多几条多小节休止。
_STRUCTURE_MAX_TOKENS = 800
_MAX_REPAIR_CHARS = 500
_MAX_ATTEMPTS = 2


class StructureBar(BaseModel):
    """一条多小节休止：页内行号、行内显示小节号、条数（全部 1 基）。"""

    model_config = ConfigDict(extra="ignore")

    row: int = Field(ge=1)
    measure: int = Field(ge=1)
    count: int = Field(ge=1, le=64)


class StructureFacts(BaseModel):
    model_config = ConfigDict(extra="ignore")

    bars: list[StructureBar] = Field(default_factory=list)


def load_prompt(version: str | None = None) -> str:
    version = version or prompt_registry.version_for("structure")
    return _PROMPT_PATH.read_text(encoding="utf-8").replace("{{promptVersion}}", version)


def build_page_crops(
    pageset: PageSet,
    images: list[Image.Image],
    out_dir: str | Path,
) -> list[Crop]:
    """每页一张：所有系统的谱表带按行拼起来（每行左端带谱号引用条）。"""
    out_path = Path(out_dir) / "crops"
    out_path.mkdir(parents=True, exist_ok=True)
    crops: list[Crop] = []
    for page_index, (page, image) in enumerate(zip(pageset.pages, images)):
        rows: list[Image.Image] = []
        tops: list[int] = []
        bottoms: list[int] = []
        lefts: list[int] = []
        rights: list[int] = []
        degs: list[float] = []
        for system in page.systems:
            if not system.measures:
                continue
            deg = (system.y1 - system.y0) / 4.0
            top = max(0, int(round(system.y0 - _TOP_PAD_DEG * deg)))
            bottom = min(image.height, int(round(system.y1 + _BOTTOM_PAD_DEG * deg)))
            header_x0 = max(0, int(round(system.headerX0)))
            header_x1 = min(image.width, int(round(system.headerX1)))
            left = max(header_x1, int(round(system.measures[0].x0)))
            right = min(image.width, int(round(system.measures[-1].x1)))
            if right - left < 8:
                continue
            header = image.crop((header_x0, top, header_x1, bottom))
            main = image.crop((left, top, right, bottom))
            gap = max(6, int(round(0.4 * deg)))
            row = Image.new("RGB", (header.width + gap + main.width, max(header.height, main.height)), "white")
            row.paste(header.convert("RGB"), (0, 0))
            row.paste(main.convert("RGB"), (header.width + gap, 0))
            rows.append(row)
            tops.append(top)
            bottoms.append(bottom)
            lefts.append(header_x0)
            rights.append(right)
            degs.append(deg)
        if not rows:
            continue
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
        if pixels > _TARGET_MP * 1e6:
            scale = math.sqrt(_TARGET_MP * 1e6 / pixels)
            canvas = canvas.resize(
                (max(1, int(round(canvas.width * scale))), max(1, int(round(canvas.height * scale)))),
                Image.LANCZOS,
            )
        path = out_path / f"structure_p{page_index + 1:02d}.png"
        canvas.save(path)
        crops.append(
            Crop(
                path=str(path),
                box=[float(min(lefts)), float(min(tops)), float(max(rights)), float(max(bottoms))],
                kind="reread",
                px=int(canvas.width * canvas.height),
                deg=float(np.median(degs)) * scale,
                has_clef=True,
            )
        )
    return crops


def _layout_suffix(page: PageSet, page_index: int) -> str:
    page_obj = page.pages[page_index]
    rows = [system for system in page_obj.systems if system.measures]
    counts = "、".join(str(len(system.measures)) for system in rows)
    return (
        f"这是第 {page_index + 1} 页，共 {len(rows)} 行；从上到下第 1..{len(rows)} 行依次是"
        f"该页的第 1..{len(rows)} 个系统，每行的小节数依次为 {counts}。"
        "请找出这一页所有多小节休止条：每条返回 row（行号，从 1 起）、"
        "measure（该行第几个显示小节，从 1 起）、count（这个条代表几小节）。"
        "没有就返回空列表。"
    )


def parse_structure(raw: str) -> StructureFacts:
    """严格解析模型输出；失败抛 `ValueError`（带截断原因）。"""
    if not raw or not raw.strip():
        raise ValueError("结构读取返回为空")
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise ValueError(f"JSON 无法解析：{exc.msg}") from exc
    try:
        return StructureFacts.model_validate(data)
    except ValidationError as exc:
        raise ValueError(f"结构不符：{exc.errors()[0].get('msg', '')}") from exc


def read_structure_page(
    pageset: PageSet,
    crop: Crop,
    page_index: int,
    provider: VisionProvider,
) -> tuple[list[StructureBar], list[dict], str | None]:
    """读一页结构（含一次修复重试）：返回该页 bars、每次调用的 usage、最后错误。

    错误语义与原逐页串行循环一致：provider 错误立即收手；解析失败重试一次；重试成功后
    这次失败原因仍留在 `error` 里（上层按页顺序取最后一个非空错误）。"""
    page_number = page_index + 1
    path = Path(crop.path)
    if not path.exists():
        return [], [], f"结构裁片不存在：{path}"
    image = ImageInput(path.read_bytes(), "image/png")
    suffix = _layout_suffix(pageset, page_index)
    usages: list[dict] = []
    last_error: str | None = None
    attempt = 0
    while attempt < _MAX_ATTEMPTS:
        attempt += 1
        request = VisionRequest(
            call_id=f"structure{page_number:02d}",
            prompt_prefix=load_prompt(),
            prompt_suffix=suffix,
            images=(image,),
            max_tokens=_STRUCTURE_MAX_TOKENS,
            thinking=False,
            prompt_version=prompt_registry.version_for("structure"),
            schema_version=SCHEMA_VERSION,
        )
        try:
            response = provider.read(request)
        except ProviderError as exc:
            return [], usages, str(exc)
        usages.append(response.usage)
        try:
            facts = parse_structure(response.content)
        except ValueError as exc:
            last_error = str(exc)[:_MAX_REPAIR_CHARS]
            suffix = _layout_suffix(pageset, page_index) + (
                " The previous reply failed validation: " + last_error
            )
            continue
        return list(facts.bars), usages, last_error
    return [], usages, last_error


def read_structure(
    pageset: PageSet,
    crops: list[Crop],
    provider: VisionProvider,
    emit=None,
    workers: int = 1,
) -> tuple[list[tuple[int, StructureBar]], list[dict], str | None]:
    """逐页读结构（`workers > 1` 时按页并行）；返回 `[(页号 1 基, bar)]`、每次调用 usage、最后错误。

    页与页之间没有依赖；并行只改变等待方式，结果与事件顺序按页号固定合并（与串行逐字段一致）。
    每个请求仍由 `read_structure_page` 用同一份代码逐字节构造（prompt/图片/max_tokens 不变）。"""
    indexed = list(enumerate(crops))
    if workers > 1 and len(indexed) > 1:
        with ThreadPoolExecutor(max_workers=min(workers, len(indexed))) as pool:
            page_results = list(
                pool.map(
                    lambda item: read_structure_page(pageset, item[1], item[0], provider),
                    indexed,
                )
            )
    else:
        page_results = [
            read_structure_page(pageset, crop, page_index, provider)
            for page_index, crop in indexed
        ]

    found: list[tuple[int, StructureBar]] = []
    usages: list[dict] = []
    last_error: str | None = None
    for page_index, (bars, page_usages, page_error) in enumerate(page_results):
        found.extend((page_index + 1, bar) for bar in bars)
        usages.extend(page_usages)
        if page_error is not None:
            last_error = page_error
        if emit is not None:
            emit(
                "skeleton", "skeleton.structure.page_done",
                page=page_index + 1, bars=len(bars), error=last_error,
            )
    return found, usages, last_error
