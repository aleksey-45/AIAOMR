"""Prompt 模板 → 版本号注册表（规格 §4.2、§13；各 `load_*` 从这里取版本）。"""

from __future__ import annotations

PROMPT_VERSIONS: dict[str, str] = {
    "system": "p1",  # p1 = SP-03 音高口径修正
    "skeleton": "p0",
    "keysig": "p0",
    "structure": "p1",  # p1 = 计数上限对齐 StructureBar.count（1–64）
    "rhythm_review": "rhythm-review-1",
    "route": "route-2",  # route-2 = opId 闭集改由权威 OperationRegistry 从后缀传入
    "correction": "correction-3",  # correction-3 = 输出形状/字段数文案修正（mute 自 correction-2 起）
}


def version_for(name: str) -> str:
    """取模板版本；未登记即报错（新增 prompt 忘了登记时测试会红）。"""
    try:
        return PROMPT_VERSIONS[name]
    except KeyError as exc:
        raise KeyError(f"prompt 未登记版本：{name}") from exc
