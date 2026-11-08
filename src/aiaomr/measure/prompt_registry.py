"""Prompt 模板 → 版本号注册表（规格 §4.2、§13；各 `load_*` 从这里取版本）。"""

from __future__ import annotations

PROMPT_VERSIONS: dict[str, str] = {
    "system": "p1",  # p1 = SP-03 音高口径修正
    "skeleton": "p0",
    "keysig": "p0",
    "structure": "p0",
    "rhythm_review": "rhythm-review-1",
    "route": "route-2",  # route-2 = opId 闭集改由权威 OperationRegistry 从后缀传入
    "correction": "correction-1",  # T6 受限 correction schema（L2 整合/纠错）
}


def version_for(name: str) -> str:
    """取模板版本；未登记即报错（新增 prompt 忘了登记时测试会红）。"""
    try:
        return PROMPT_VERSIONS[name]
    except KeyError as exc:
        raise KeyError(f"prompt 未登记版本：{name}") from exc
