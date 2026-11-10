"""节奏复审（实验）：只看五线谱、只判节奏，几何参考节奏进后缀（AD-06..AD-08）。

这一层只做"把 staff-only 裁片 + 参考节奏变成结构化节奏事实并校验形状"：
不判断对错、不写回 `MeasureRead`、不参与正式读谱；音高字段一律拒绝（G3）。
"""

from __future__ import annotations

import json
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from pydantic import BaseModel, ConfigDict, Field, ValidationError

from ..kernel.config import Config
from ..kernel.contracts import (
    MeasureTask,
    RhythmReviewBeat,
    RhythmReviewMeasure,
    RhythmReviewResult,
)
from ..kernel.errors import ErrorCode
from ..kernel.ir import Duration, SCHEMA_VERSION
from ..providers.base import ImageInput, ProviderError, VisionProvider, VisionRequest
from . import prompt_registry
from .read import concurrency_limit, max_tokens_for
from .schema import MAX_REPAIR_CHARS, SchemaError

_PROMPT_PATH = Path(__file__).parent / "prompts" / "rhythm_review.md"
#: 复审 prompt 版本（注册表是唯一真相；调用记录用它，V-08）。
PROMPT_VERSION = prompt_registry.version_for("rhythm_review")
_MAX_SCHEMA_ATTEMPTS = 2
# TAB 带抹白起点：TAB 顶线上方 0.50 格起整片置白（§5.2；谱号区与五线谱带保留）。
_RHYTHM_REVIEW_TAB_MASK_PAD_DEG = 0.50


def mask_tab_band(
    image: np.ndarray,
    staff_lines: list[float],
    crop_box: tuple[float, float, float, float],
    tab_top: float | None = None,
    pad_deg: float = _RHYTHM_REVIEW_TAB_MASK_PAD_DEG,
    scale: float = 1.0,
) -> np.ndarray:
    """把裁片里 TAB 带整片抹白，只留五线谱带 + 谱号区 + 谱表下方的加线（AD-06）。

    `staff_lines` 是页面坐标的五条谱线 y；`crop_box=(left, top, right, bottom)` 是裁片
    在页面里的位置；`tab_top` 是 TAB 带顶线 y（0/None = 没有 TAB，整片保留）。
    抹白起点 = TAB 顶线上方 `pad_deg` 个行距——不能从五线谱末线开始抹，否则会切掉
    谱表下方的加线/低音音符头（这会让复审丢拍）。
    """
    result = image.copy()
    lines = [float(value) for value in staff_lines]
    if len(lines) < 2 or result.size == 0 or not tab_top:
        return result
    deg = (lines[-1] - lines[0]) / (len(lines) - 1)
    cut = int(np.floor((float(tab_top) - pad_deg * deg - float(crop_box[1])) * max(scale, 1e-6)))
    cut = max(0, min(result.shape[0], cut))
    result[cut:, :] = 255
    return result


class _Model(BaseModel):
    # 复审 schema 必须拒绝音高字段：`extra="forbid"` 让 notes/pitch/string/fret 直接报错。
    model_config = ConfigDict(extra="forbid")


class ReviewBeat(_Model):
    duration: Duration
    dots: int = Field(default=0, ge=0, le=2)
    rest: bool = False


class ReviewMeasure(_Model):
    index: int = Field(ge=1)
    beats: list[ReviewBeat] = Field(default_factory=list)
    unreadable: bool = False


class ReviewResponse(_Model):
    measures: list[ReviewMeasure]


def load_review_prompt(version: str = PROMPT_VERSION) -> str:
    """读稳定前缀（逐字节不变，为了命中缓存，V-11）。"""
    return _PROMPT_PATH.read_text(encoding="utf-8").replace("{{promptVersion}}", version)


def validate_review(raw: str) -> ReviewResponse:
    """严格解析复审输出；失败抛 `SchemaError`（消息截断，可直接回给模型）。"""
    if not raw or not raw.strip():
        raise SchemaError("模型返回为空")
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise SchemaError(f"JSON 无法解析：{exc.msg} at {exc.pos}") from exc
    try:
        return ReviewResponse.model_validate(data)
    except ValidationError as exc:
        first = exc.errors()[0]
        location = ".".join(str(part) for part in first.get("loc", ()))
        raise SchemaError(f"结构不符：{location}: {first.get('msg', '')}"[:MAX_REPAIR_CHARS]) from exc


def build_review_suffix(hints: dict) -> str:
    """可变后缀：小节号、拍号、几何参考节奏（或"机器读不出"）。"""
    measures = str(hints.get("measures") or "")
    signature = str(hints.get("timeSignature") or "4/4")
    reference = hints.get("rhythmReference")
    lines = [f"请复核第 {measures} 小节的节奏。", f"- 拍号：{signature}"]
    if reference:
        lines.append(
            f"- 机器参考节奏（r=休止，.=附点；以图为准，参考可能有错）：{reference}"
        )
    elif hints.get("referenceMode") == "without":
        lines.append("- 本次不提供参考节奏；请独立按五线谱判断。")
    else:
        lines.append("- 机器读不出本小节的参考节奏；请独立按五线谱判断。")
    lines.append("- 只输出节奏：不要输出音高/弦号/品数/notes；判不出整小节写 unreadable=true。")
    return "\n".join(lines)


def _convert(parsed: ReviewResponse, task: MeasureTask) -> list[RhythmReviewMeasure]:
    expected = [box.index for box in task.measures]
    got = [measure.index for measure in parsed.measures]
    if got != expected:
        raise SchemaError(f"小节号不匹配：请求 {expected}，返回 {got}")
    reviews: list[RhythmReviewMeasure] = []
    for measure in parsed.measures:
        if measure.unreadable:
            reviews.append(RhythmReviewMeasure(index=measure.index, beats=[],
                                               unreadable=True))
            continue
        reviews.append(RhythmReviewMeasure(
            index=measure.index,
            beats=[RhythmReviewBeat(duration=beat.duration, dots=beat.dots, rest=beat.rest)
                   for beat in measure.beats],
            unreadable=False,
        ))
    return reviews


def _review_one(
    task: MeasureTask, provider: VisionProvider, cfg: Config
) -> RhythmReviewResult:
    if not task.crop.has_clef:
        raise ValueError(f"裁片不含谱号区，禁止送出（RD-04/AD-06）：{task.callId}")
    image_path = Path(task.crop.path)
    if not image_path.exists():
        raise ValueError(f"裁片文件不存在：{image_path}")
    image = ImageInput(image_path.read_bytes(), "image/png")
    hints = task.hints or {}
    suffix = build_review_suffix(hints)
    attempts = 0
    usage_total: dict = {}
    last_error: SchemaError | None = None
    while attempts < _MAX_SCHEMA_ATTEMPTS:
        attempts += 1
        request = VisionRequest(
            call_id=task.callId,
            prompt_prefix=load_review_prompt(),
            prompt_suffix=suffix,
            images=(image,),
            max_tokens=max_tokens_for(cfg.provider.max_tokens_rule, len(task.measures)),
            thinking=bool(cfg.provider.thinking),
            prompt_version=PROMPT_VERSION,
            schema_version=SCHEMA_VERSION,
        )
        try:
            response = provider.read(request)
        except ProviderError as exc:
            return RhythmReviewResult(callId=task.callId, reviews=[], usage=None,
                                      errorCode=exc.code, attempts=attempts)
        for key, value in (response.usage or {}).items():
            if isinstance(value, int):
                usage_total[key] = usage_total.get(key, 0) + value
        try:
            parsed = validate_review(response.content)
            reviews = _convert(parsed, task)
        except SchemaError as exc:
            last_error = exc
            suffix = build_review_suffix(hints) + \
                " The previous reply failed validation: " + str(exc)[:MAX_REPAIR_CHARS]
            continue
        return RhythmReviewResult(callId=task.callId, reviews=reviews,
                                  usage=usage_total, errorCode=None, attempts=attempts)
    del last_error  # 具体原因已随修复重问发回模型；这里只报统一错误码
    return RhythmReviewResult(callId=task.callId, reviews=[], usage=None,
                              errorCode=ErrorCode.E_VLM_SCHEMA, attempts=attempts)


def review_systems(
    tasks: list[MeasureTask],
    provider: VisionProvider,
    cfg: Config,
    emit=None,
) -> list[RhythmReviewResult]:
    """按裁片复审节奏；每个任务一次调用（裁片已经保证 ≤8 小节、≤1.6 MP）。"""
    if not tasks:
        return []
    workers = max(1, min(concurrency_limit(cfg, provider), len(tasks)))

    def run(task: MeasureTask) -> RhythmReviewResult:
        if emit is not None:
            emit("rhythm_review", "review.call.started", callId=task.callId,
                 system=task.system)
        result = _review_one(task, provider, cfg)
        if emit is not None:
            emit("rhythm_review", "review.call.finished", callId=task.callId,
                 system=task.system, errorCode=result.errorCode.value
                 if result.errorCode else None)
        return result

    if workers == 1:
        return [run(task) for task in tasks]
    with ThreadPoolExecutor(max_workers=workers) as pool:
        return list(pool.map(run, tasks))
