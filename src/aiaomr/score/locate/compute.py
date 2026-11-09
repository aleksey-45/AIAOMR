"""GPU 设备探测与静默回落：纯基础设施，不含任何业务判据（G2，spec §1.8）。

默认策略：有可用 GPU 后端就用 GPU；没有/失败/显式关闭时**静默回落 CPU**——回落只记
`gpu.fallback` warning 事件，不改退出码、不阻断、不影响产物（spec §1.8）。

懒加载：本模块只 import 标准库；GPU 后端在 `select_device()` 里通过适配器候选懒导入，
未安装依赖的机器（CI/本机默认）全程不 import cupy/torch，`gpu_available()` 恒 False。

探测顺序：CLI `--no-gpu` > 环境 `AIAOMR_GPU=0` > 配置 `compute.device`
→ 驱动/设备可见 → 后端懒导入 + 一次小算子自检 → 固定设备。
"""

from __future__ import annotations

import importlib.util
import os
import shutil
from dataclasses import dataclass
from typing import Any, Callable

#: `compute.device` 的合法取值（规格 §5.1 登记）。
DEVICE_AUTO = "auto"
DEVICE_CUDA = "cuda"
DEVICE_CPU = "cpu"
DEVICES = frozenset({DEVICE_AUTO, DEVICE_CUDA, DEVICE_CPU})

#: 回落原因枚举（`gpu.fallback.data.reason`，规格 §10.4 登记）。
REASON_DISABLED = "disabled"
REASON_NO_DEVICE = "no_device"
REASON_NO_BACKEND = "no_backend"
REASON_INIT_FAILED = "init_failed"
REASON_OOM = "oom"
REASON_BAD_PAYLOAD = "bad_payload"
REASONS = frozenset({REASON_DISABLED, REASON_NO_DEVICE, REASON_NO_BACKEND,
                     REASON_INIT_FAILED, REASON_OOM, REASON_BAD_PAYLOAD})

def _cupy_factory() -> Any:
    """CuPy 后端工厂：import cupy / 建单例 context / 小 NCC 自检都发生在调用时。"""
    from .staff.gpu_backend import create_backend

    return create_backend()


def _backend_candidates() -> tuple[tuple[str, Callable[[], Any]], ...]:
    """GPU 后端适配器候选；工厂内部才 import 后端并做小算子自检（缺包 ImportError）。

    G3a 在此登记 CuPy；G3b 按 Lead 决策把 `select_device` 改成廉价探测、真实 init 挪到 read
    阶段（届时 `gpu.detected` 只在真实初始化成功后发）。
    """
    return (("cupy", _cupy_factory),)


@dataclass(frozen=True)
class DeviceInfo:
    """一次设备选择的结论：实际设备、后端版本与回落原因（`reason=None` 表示真用 GPU）。"""

    requested: str
    device: str
    backend: str | None = None
    version: str | None = None
    name: str | None = None
    reason: str | None = None


def _env_gpu_disabled() -> bool:
    value = os.environ.get("AIAOMR_GPU")
    return value is not None and value.strip().lower() in {"0", "false", "no", "off"}


def _requested_device(config: Any, no_gpu: bool) -> str:
    if no_gpu or _env_gpu_disabled():
        return DEVICE_CPU
    device = getattr(getattr(config, "compute", None), "device", DEVICE_AUTO)
    return device if device in DEVICES else DEVICE_AUTO


def _cuda_device_visible() -> bool:
    """驱动/设备可见：`nvidia-smi` 存在，且没被 `CUDA_VISIBLE_DEVICES` 屏蔽。"""
    visible = os.environ.get("CUDA_VISIBLE_DEVICES")
    if visible is not None and visible.strip().lower() in {"", "-1", "none"}:
        return False
    return shutil.which("nvidia-smi") is not None


def _module_available(name: str) -> bool:
    try:
        return importlib.util.find_spec(name) is not None
    except (ImportError, ValueError):  # 父包损坏/名字非法都当没有
        return False


def _failure_reason(exc: BaseException) -> str:
    message = str(exc).lower()
    if "out of memory" in message or "oom" in type(exc).__name__.lower():
        return REASON_OOM
    return REASON_INIT_FAILED


def _cpu_info(requested: str, reason: str) -> tuple[None, DeviceInfo]:
    return None, DeviceInfo(requested=requested, device=DEVICE_CPU, reason=reason)


def probe_device(config: Any, no_gpu: bool = False) -> DeviceInfo:
    """启动期廉价探测：只判"是否可能用 GPU"，不 import 后端、不建 context。

    `reason=None` 表示"有可能"（真实 init 在 read 阶段）；否则给出启动期可判定的回落原因
    （disabled/no_device/no_backend）。任何异常按 init_failed 处理、不抛。
    """
    requested = DEVICE_AUTO
    try:
        requested = _requested_device(config, no_gpu)
        if requested == DEVICE_CPU:
            return DeviceInfo(requested=requested, device=DEVICE_CPU, reason=REASON_DISABLED)
        if not _cuda_device_visible():
            return DeviceInfo(requested=requested, device=DEVICE_CPU, reason=REASON_NO_DEVICE)
        for module_name, _factory in _backend_candidates():
            if _module_available(module_name):
                return DeviceInfo(requested=requested, device=DEVICE_CUDA,
                                  backend=module_name, reason=None)
        return DeviceInfo(requested=requested, device=DEVICE_CPU, reason=REASON_NO_BACKEND)
    except Exception:  # noqa: BLE001 - 探测只回落，不许把主链路带崩
        return DeviceInfo(requested=requested, device=DEVICE_CPU, reason=REASON_INIT_FAILED)


def select_device(config: Any, no_gpu: bool = False) -> tuple[Any | None, DeviceInfo]:
    """探测并立即初始化后端（run 启动走 `probe_device`）；失败只回落 CPU，绝不抛异常（§1.8）。"""
    requested = DEVICE_AUTO
    try:
        requested = _requested_device(config, no_gpu)
        if requested == DEVICE_CPU:
            return _cpu_info(requested, REASON_DISABLED)
        if not _cuda_device_visible():
            return _cpu_info(requested, REASON_NO_DEVICE)
        for _module_name, factory in _backend_candidates():
            try:
                backend = factory()
            except ImportError:
                continue
            except Exception as exc:  # noqa: BLE001 - 初始化失败/OOM 都只回落
                return _cpu_info(requested, _failure_reason(exc))
            return backend, DeviceInfo(
                requested=requested, device=DEVICE_CUDA,
                backend=getattr(backend, "name", None),
                version=getattr(backend, "version", None),
                name=getattr(backend, "device_name", None),
            )
        return _cpu_info(requested, REASON_NO_BACKEND)
    except Exception:  # noqa: BLE001 - 探测本身也绝不许把主链路带崩
        return _cpu_info(requested, REASON_INIT_FAILED)


def gpu_available() -> bool:
    """是否有可用 GPU 加速后端（轻量检查：只查可见性与包存在性，不 import 后端）。"""
    try:
        if _env_gpu_disabled() or not _cuda_device_visible():
            return False
        return any(_module_available(name) for name, _factory in _backend_candidates())
    except Exception:  # noqa: BLE001 - 只回答布尔，不许抛
        return False


__all__ = [
    "DEVICE_AUTO",
    "DEVICE_CUDA",
    "DEVICE_CPU",
    "DEVICES",
    "DeviceInfo",
    "REASON_DISABLED",
    "REASON_INIT_FAILED",
    "REASON_NO_BACKEND",
    "REASON_NO_DEVICE",
    "REASON_OOM",
    "REASONS",
    "gpu_available",
    "probe_device",
    "select_device",
]
