"""input 阶段的 class-5 扩展（C2）：帧对齐/去重/拼页。

class-5 输入是同一滚动视频的多帧截图：定位前先把帧按内容顺序排好、把跨帧重复的系统带
去重，产物落 `class5-align.json` 并挂到 `ctx.class5_alignment`，供后续阶段/C4 拼页使用。
本模块只处理 class 5；class 1/3/6 的输入阶段行为不变（直接返回 False）。
"""

from __future__ import annotations

from pathlib import Path

from ..score.class5.align import PageAssembly, align_frames
from .helpers import write_json

#: class-5 输入类别（规格 §1.1：视频截图/播放器画面）。
CLASS5 = 5
ALIGN_ARTIFACT = "class5-align.json"


def stage_class5_align(ctx) -> bool:
    """class-5：跑帧对齐/去重/拼页；失败只发 warning 不阻断。返回是否执行。"""
    if int(ctx.args.input_class) != CLASS5:
        return False
    try:
        assembly = align_frames(list(ctx.pages))
    except Exception as exc:  # noqa: BLE001 - 对齐失败只降级，不能阻断输入阶段
        ctx.reporter.emit(
            "input", "class5.align.failed", level="warn",
            error=type(exc).__name__, message=str(exc)[:300],
        )
        return False
    out_dir = Path(ctx.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    write_json(out_dir / ALIGN_ARTIFACT, assembly.summary())
    ctx.class5_alignment = assembly
    ctx.reporter.emit(
        "input", "class5.align.done",
        frames=len(assembly.frame_order),
        systems=len(assembly.bands),
        deduped=sum(len(record.dropped) for record in assembly.dedupe),
        orderSource=assembly.order_source,
        warnings=list(assembly.warnings),
    )
    return True


__all__ = ["ALIGN_ARTIFACT", "CLASS5", "PageAssembly", "stage_class5_align"]
