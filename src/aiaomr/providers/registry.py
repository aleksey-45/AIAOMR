"""按名字取 provider；没注册的名字启动即报错（§2.3.2 checklist 第 2 条）。"""

from __future__ import annotations

from pathlib import Path

from ..kernel.config import ConfigError
from .base import VisionProvider
from .deepseek_flash import CAPS, DeepSeekClient, StubClient

#: CLI `--provider` 的默认值。厂商字面量只允许出现在 providers/（LAY-07）。
DEFAULT_PROVIDER = "deepseek_flash"


def get_provider(
    name: str,
    api_key: str | None = None,
    offline_dir: str | Path | None = None,
    record_dir: str | Path | None = None,
) -> VisionProvider:
    """`name` 必须与 `configs/providers/<name>.toml` 对应；未知名字直接报错。

    厂商能力来自 `caps.py`，与 `Config` 无关：provider 文件只提供并发/thinking/max_tokens
    这类策略参数，由调用方决定怎么用（模型名、重试次数只在 caps 里）。
    """
    normalized = name.replace("-", "_")
    if normalized == "stub":
        if offline_dir is None:
            raise ConfigError("provider stub 需要 --replay-dir（回放目录）")
        return StubClient(CAPS, offline_dir)
    if normalized == "deepseek_flash":
        if offline_dir is not None:
            return StubClient(CAPS, offline_dir)
        return DeepSeekClient(CAPS, api_key=api_key, record_dir=record_dir)
    raise ConfigError(f"未注册的 provider：{name}")
