"""模型返回的小节读数：结构校验（规格 §2.3.1 的 G2/G3 两道闸）。

`validate` 先做严格 `json.loads`（G2，禁止用正则抠），再用 pydantic 校验形状（G3）。
业务判断（A1–A12）不在这里，属于验算层。
"""

from __future__ import annotations

import json

from pydantic import BaseModel, ConfigDict, Field, ValidationError, model_validator

from ..kernel.ir import Duration

#: 重试时回传给模型的错误摘要上限（字符）：不许把上一次完整回复贴回去（AGENTS 红线）。
MAX_REPAIR_CHARS = 500
#: 文本调用重试的可变后缀分隔句（route/correction 共用同一句，避免两处各写一份）。
REPAIR_SUFFIX = "\n上一次回复未通过校验，请只输出规定形状的 json："

__all__ = ["MAX_REPAIR_CHARS", "REPAIR_SUFFIX", "ModelBeat", "ModelMeasure", "ModelNote",
           "ModelResponse", "SchemaError", "validate"]


class SchemaError(ValueError):
    """模型输出没通过结构校验；消息已截断，可以直接回给模型（V-05b）。"""


class _Model(BaseModel):
    model_config = ConfigDict(extra="ignore")


class ModelNote(_Model):
    # 弦号由程序按 TAB 线位置算（几何定坐标）；模型不需要也不应该猜弦号。
    string: int | None = Field(default=None, ge=1, le=6)
    fret: int = Field(ge=0, le=36)
    # 音高是可选的对账项：最终音高由调弦 + 品数算（F-01），模型读不准五线谱就不给。
    pitch: int | None = Field(default=None, ge=0, le=127)
    digit: str | None = None
    tie: bool = False
    tieFromPrevious: bool = False


class ModelBeat(_Model):
    duration: Duration
    dots: int = Field(default=0, ge=0, le=2)
    rest: bool = False
    notes: list[ModelNote] = Field(default_factory=list)

    @model_validator(mode="after")
    def _notes_unless_rest(self) -> "ModelBeat":
        # 非休止拍却没有音符是模型输出形状错误，不是"读不出来"；必须让 G3 拦下来
        # （否则会一路带到写文件前的校验，报"既没有音符也没有标休止"）。
        if not self.rest and not self.notes:
            raise ValueError("非休止拍必须有音符；整拍休止请把 rest 设为 true")
        return self


class ModelMeasure(_Model):
    index: int = Field(ge=1)
    beats: list[ModelBeat] = Field(default_factory=list)
    unreadable: bool = False
    # 谱面印刷的小节号（没有就省略）；多小节休止的条数（普通小节省略）。
    printed: int | None = None
    multiRest: int = Field(default=1, ge=1, le=64)


class ModelResponse(_Model):
    measures: list[ModelMeasure]


def validate(raw: str) -> ModelResponse:
    """严格解析并校验；失败抛 `SchemaError`（带截断后的原因）。"""
    if not raw or not raw.strip():
        raise SchemaError("模型返回为空")
    try:
        data = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise SchemaError(f"JSON 无法解析：{exc.msg} at {exc.pos}") from exc
    try:
        return ModelResponse.model_validate(data)
    except ValidationError as exc:
        first = exc.errors()[0]
        location = ".".join(str(part) for part in first.get("loc", ()))
        raise SchemaError(f"结构不符：{location}: {first.get('msg', '')}"[:MAX_REPAIR_CHARS]) from exc
