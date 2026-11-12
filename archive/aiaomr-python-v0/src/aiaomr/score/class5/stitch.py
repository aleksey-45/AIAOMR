"""class-5 整曲拼页：按装配顺序把去重后的系统带机械裁切、堆叠成一页。

每带取来源帧全宽、y=`band_top..band_bottom`（半开区间）为主；**首带保留帧顶**（上界取 0），
让页顶标题条/`♩=96` 这类 header 证据进入骨架裁片。页首/带间/页尾各留固定白缝；
产物 `class5-pages/page01.png` 原子写。只做裁切与粘贴，不做生成式擦除。

`consensus` 打开时（默认）在拼页后用多帧一致性结果替换 canvas 像素（抑制视频压缩噪声与
随页面移动的屏固定水印）；多帧一致性失败或尺寸不符时回退旧拼接像素，只在载荷里记降级原因。
"""

from __future__ import annotations

from collections.abc import Sequence
from pathlib import Path

import numpy as np
from PIL import Image

from .align import PageAssembly, SystemBand
from .consensus import build_consensus
from .scroll import estimate_offsets, stitch_scroll

#: 拼页白缝（px）：页首、带间、页尾各一条，宽度与帧图相同。
_GAP_PX = 40
#: 拼页产物相对 `out_dir` 的子目录与文件名（class-5 当前只有一页）。
_PAGES_DIR = "class5-pages"
_PAGE_NAME = "page01.png"


def _crop_full_width(image: Image.Image, band: SystemBand,
                     keep_frame_top: bool) -> tuple[Image.Image, int, int]:
    """一个系统带 → 来源帧全宽裁片 + 实际裁切上下界；上下界夹在帧内。"""
    top = 0 if keep_frame_top else max(0, min(int(band.band_top), image.height))
    bottom = max(top, min(int(band.band_bottom), image.height))
    return image.crop((0, top, image.width, bottom)), top, bottom


def _band_meta(band: SystemBand, y: int, height: int,
               source_top: int, source_bottom: int) -> dict:
    """一个带在拼页上的落点与来源裁切区间（`y` 是半开区间），供诊断/C4 对照。"""
    return {
        "page": band.page, "system": band.system,
        "printed_first": band.printed_first, "source_frame": band.source_frame,
        "local_id": band.local_id, "band_top": band.band_top,
        "band_bottom": band.band_bottom, "source_y": [source_top, source_bottom],
        "y": [y, y + height],
    }


def _open_frame(path: str) -> Image.Image:
    return Image.open(path).convert("RGB")


def _consensus_pixels(assembly: PageAssembly, frames: list[str],
                      sources: dict[int, Image.Image], page_bands: list[dict],
                      size: tuple[int, int]) -> tuple[np.ndarray | None, dict]:
    """多帧一致性页 + stats；失败/尺寸不符返回 (None, 降级原因)，由调用方保留旧像素。"""
    try:
        page, stats = build_consensus(
            assembly, frames, page_bands,
            images={index + 1: image for index, image in sources.items()},
            page_size=size)
    except Exception as exc:  # noqa: BLE001 - 一致性拼页失败只降级，不能阻断拼页
        return None, {"used": False, "error": type(exc).__name__,
                      "message": str(exc)[:300]}
    if page.dtype != np.uint8 or page.shape != (size[1], size[0], 3):
        return None, {"used": False, "error": "ShapeMismatch",
                      "message": f"一致性页尺寸 {page.shape} 与拼页 {size} 不一致"}
    return page, stats


def stitch_pages(assembly: PageAssembly, frame_paths: Sequence[str],
                 out_dir: Path, *, consensus: bool = True) -> dict:
    """按 `assembly.bands` 顺序裁切堆叠成一页并原子写出，返回拼页正文载荷。"""
    frames = [str(path) for path in frame_paths]
    offsets = estimate_offsets(frames)
    if len(frames) >= 5 and offsets is not None:
        page_path, width, height = stitch_scroll(frames, offsets, Path(out_dir))
        return {
            "frames": len(frames),
            "systems": 0,
            "frameOrder": list(assembly.frame_order),
            "gapPx": 0,
            "mode": "scroll",
            "scrollOffsets": list(offsets),
            "pages": [{"path": f"{_PAGES_DIR}/{_PAGE_NAME}",
                       "width": width, "height": height}],
            "bands": [],
        }
    bands = list(assembly.bands)
    if not bands:
        raise ValueError("装配结果没有系统带，无法拼页")
    sources: dict[int, Image.Image] = {}
    crops: list[Image.Image] = []
    canvas: Image.Image | None = None
    consensus_payload: dict | None = None
    try:
        for band in bands:
            index = band.source_frame - 1
            if index not in sources:
                sources[index] = _open_frame(frames[index])
        width = max(image.width for image in sources.values())
        pieces = []
        for index, band in enumerate(bands):
            crop, top, bottom = _crop_full_width(
                sources[band.source_frame - 1], band, keep_frame_top=index == 0)
            pieces.append((band, crop, top, bottom))
        crops = [piece for _band, piece, _top, _bottom in pieces]
        height = sum(piece.height for piece in crops) + _GAP_PX * (len(crops) + 1)
        canvas = Image.new("RGB", (width, height), (255, 255, 255))
        page_bands: list[dict] = []
        y = _GAP_PX
        for band, piece, top, bottom in pieces:
            canvas.paste(piece, (0, y))
            page_bands.append(_band_meta(band, y, piece.height, top, bottom))
            y += piece.height + _GAP_PX
        if consensus:
            array, consensus_payload = _consensus_pixels(
                assembly, frames, sources, page_bands, (width, height))
            if array is not None:
                canvas.close()
                canvas = Image.fromarray(array)
        page_path = Path(out_dir) / _PAGES_DIR / _PAGE_NAME
        page_path.parent.mkdir(parents=True, exist_ok=True)
        temporary = page_path.with_name(page_path.name + ".tmp")
        canvas.save(temporary, format="PNG")
        temporary.replace(page_path)
    finally:
        for image in [*sources.values(), *crops]:
            image.close()
        if canvas is not None:
            canvas.close()
    return {
        "frames": len(frames),
        "systems": len(bands),
        "frameOrder": list(assembly.frame_order),
        "gapPx": _GAP_PX,
        "pages": [{"path": f"{_PAGES_DIR}/{_PAGE_NAME}",
                   "width": width, "height": height}],
        "bands": page_bands,
        **({"consensus": consensus_payload} if consensus_payload is not None else {}),
    }


__all__ = ["stitch_pages"]
