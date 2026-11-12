"""按名字取 provider；没注册的名字启动即报错（§2.3.2 checklist 第 2 条）。

provider client（含 requests/urllib3）只在真正建调用端时懒 import（T23b）。
"""

from __future__ import annotations

from pathlib import Path

from ..kernel.config import ConfigError
from .base import VisionProvider

#: CLI `--provider` 的默认值。厂商字面量只允许出现在 providers/（LAY-07）。
DEFAULT_PROVIDER = "deepseek_flash"
_KNOWN = frozenset({"stub", "deepseek_flash"})


def get_provider(
    name: str,
    api_key: str | None = None,
    offline_dir: str | Path | None = None,
    record_dir: str | Path | None = None,
) -> VisionProvider:
    """按名字建调用端（stub 回放 / 真实 provider）；未注册名字抛 `ConfigError`。"""
    normalized = name.replace("-", "_")
    if normalized not in _KNOWN:
        raise ConfigError(f"未注册的 provider：{name}")
    # 惰性 import：注册名检查与参数校验不付 HTTP 栈的启动成本（T23b）。
    from .deepseek_flash import CAPS, DeepSeekClient, StubClient

    if normalized == "stub":
        if offline_dir is None:
            raise ConfigError("provider stub 需要 --replay-dir（回放目录）")
        return StubClient(CAPS, offline_dir)
    if offline_dir is not None:
        return StubClient(CAPS, offline_dir)
    return DeepSeekClient(CAPS, api_key=api_key, record_dir=record_dir)
