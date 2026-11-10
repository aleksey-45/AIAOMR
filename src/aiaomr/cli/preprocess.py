"""locate 前的机械预处理阶段（I3）：画像 → deskew/lowres；干净页严格 no-op。

约定：
- 只在 `|skew| > 1.0°` / `MP < 1.6` 时动作；不触发的页**不写文件、不发事件、不改路径**，
  保证干净四曲的 16 个产物 sha 逐字节不变。
- 处理后的页写 `<out>/preprocess/pageNN_<op>.png`（PNG 无损、先临时文件再改名），并把
  `ctx.pages` 换成处理后的路径；locate 随后按新路径重新定位（坐标天然是旋转/放大后的）。
- `preprocess.json` 记版本、源 sha、逐页操作与尺寸，供 `--resume` 与审计；`--resume` 且
  `pageset.json` 已存在时直接跳过（几何结果已缓存）。
- 失败降级：画像/变换的任何异常只发 warning，保留原图继续，不阻断。
"""

from __future__ import annotations

import time
from pathlib import Path

from PIL import Image

from ..score.locate.page import load_rgb_image
from ..score.preprofile import (
    OP_DESKEW,
    OP_LOWRES,
    PREPROCESS_VERSION,
    PreOp,
    apply_plan,
    measure_preprofile,
    plan_preprocess,
)
from .context import RunContext
from .helpers import PREPROCESS_MANIFEST, write_json

STAGE = "preprocess"
#: 逐页处理产物目录名；只在真的触发操作时创建。
OUTPUT_DIR = "preprocess"


def load_page_image(path: str) -> Image.Image:
    """读图（先按 EXIF 转正、统一 RGB）；PNG 走 imagecodecs 快解（懒 import，失败回落 PIL）。"""
    return load_rgb_image(path)


def _save_atomic(image: Image.Image, path: Path) -> None:
    """PNG 原子写：先临时文件再改名（规格：产物不许半截）。"""
    temporary = path.with_name(path.name + ".tmp")
    image.save(temporary, format="PNG")
    temporary.replace(path)


def _ops_by_page(ops: tuple[PreOp, ...]) -> dict[int, list[PreOp]]:
    grouped: dict[int, list[PreOp]] = {}
    for op in ops:
        grouped.setdefault(op.page, []).append(op)
    return grouped


def _manifest_entry(page: int, ops: list[PreOp], before: Image.Image,
                    after: Image.Image, source: str, output: str) -> dict:
    return {
        "page": page,
        "ops": [op.op_id for op in ops],
        "angleDeg": next((op.angle_deg for op in ops if op.op_id == OP_DESKEW), None),
        "targetMp": next((op.target_mp for op in ops if op.op_id == OP_LOWRES), None),
        "source": source,
        "output": output,
        "sizeBefore": [before.width, before.height],
        "sizeAfter": [after.width, after.height],
    }


def stage_preprocess(ctx: RunContext) -> None:
    """按画像执行 deskew/lowres；干净页 no-op，失败只降级不阻断。

    解码结果挂 `ctx.preloaded_images` 供 locate 复用（每页只解码一次，T8）；干净页不发
    阶段事件（spec PP-05），耗时只记到 `ctx.stage_ms["preprocess"]`（写进 metrics.json）。"""
    if ctx.args.resume and (ctx.out_dir / "pageset.json").exists():
        return
    started = time.monotonic()
    try:
        images = [load_page_image(str(path)) for path in ctx.pages]
        profile = measure_preprofile(images)
        ops = plan_preprocess(profile)
    except Exception as exc:  # noqa: BLE001 - 预处理只是增强，任何失败都回落原图
        ctx.reporter.emit(STAGE, "preprocess.failed", level="warn",
                          code=type(exc).__name__, message=str(exc)[:300])
        _record_duration(ctx, started)
        return
    ctx.preprofile = profile
    ctx.preloaded_images = list(images)
    _record_duration(ctx, started)
    if not ops:
        return
    try:
        processed = apply_plan(images, ops)
        output_dir = ctx.out_dir / OUTPUT_DIR
        output_dir.mkdir(parents=True, exist_ok=True)
        new_pages = list(ctx.pages)
        entries = []
        for page, page_ops in sorted(_ops_by_page(ops).items()):
            source = str(ctx.pages[page])
            output = output_dir / f"page{page + 1:02d}_preprocessed.png"
            _save_atomic(processed[page], output)
            new_pages[page] = str(output)
            entries.append(_manifest_entry(page, page_ops, images[page],
                                           processed[page], source, str(output)))
            ctx.reporter.emit(
                STAGE, "preprocess.applied", page=page,
                ops=[op.op_id for op in page_ops],
                angleDeg=entries[-1]["angleDeg"],
                targetMp=entries[-1]["targetMp"],
                sizeBefore=entries[-1]["sizeBefore"],
                sizeAfter=entries[-1]["sizeAfter"],
                profile={
                    "megapixels": round(profile.pages[page].megapixels, 4),
                    "skewDeg": profile.pages[page].skew_deg,
                    "colorRatio": round(profile.pages[page].color_ratio, 4),
                },
            )
        write_json(ctx.out_dir / PREPROCESS_MANIFEST, {
            "version": PREPROCESS_VERSION,
            "inputSha256": getattr(ctx, "sha", ""),
            "pages": entries,
        })
        # 处理后的像素与新的 `ctx.pages` 路径同源，locate 直接复用。
        ctx.preloaded_images = list(processed)
        ctx.pages = new_pages
        ctx.reporter.emit(STAGE, "preprocess.done", pages=len(entries))
    except Exception as exc:  # noqa: BLE001 - 写盘/变换失败也只回原始图
        ctx.reporter.emit(STAGE, "preprocess.failed", level="warn",
                          code=type(exc).__name__, message=str(exc)[:300])
        return


def _record_duration(ctx: RunContext, started: float) -> None:
    """只记耗时、不发事件（干净页 PP-05）；metrics 写盘处直接读 `ctx.stage_ms`。"""
    stage_ms = getattr(ctx, "stage_ms", None)
    if stage_ms is not None:
        stage_ms[STAGE] = int((time.monotonic() - started) * 1000)
