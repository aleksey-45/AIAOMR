"""GPU 设备探测与静默回落（G2，spec §1.8/§1.3）。

口径：
- 优先级：CLI `--no-gpu` > 环境 `AIAOMR_GPU=0` > 配置 `compute.device`；
- 任何探测失败（无设备/无后端/初始化失败/OOM）只回落 CPU + 原因枚举，**不抛异常**；
- 模块导入与探测都不许 import GPU 后端（懒加载），无后端时 `gpu_available()` 恒 False。
"""

from __future__ import annotations

import os
import subprocess
import sys
from dataclasses import FrozenInstanceError
from pathlib import Path

import pytest

from aiaomr.kernel.config import ConfigError, load_config
from aiaomr.score.locate import compute

ROOT = Path(__file__).resolve().parents[3]


def _config(device: str = "auto"):
    return load_config("deepseek_flash", overrides={"compute.device": device})


@pytest.fixture(autouse=True)
def _clean_env(monkeypatch):
    monkeypatch.delenv("AIAOMR_GPU", raising=False)
    monkeypatch.delenv("CUDA_VISIBLE_DEVICES", raising=False)


def _visible(monkeypatch, visible: bool = True) -> None:
    monkeypatch.setattr(compute, "_cuda_device_visible", lambda: visible)


def _backends(monkeypatch, *factories) -> None:
    candidates = tuple(
        (f"fake{index}", factory) for index, factory in enumerate(factories)
    )
    monkeypatch.setattr(compute, "_backend_candidates", lambda: candidates)


class _FakeBackend:
    name = "fake"
    version = "9.9.9"
    device_name = "Fake GPU 0"


# --- 显式关闭（优先级） ------------------------------------------------------


def test_no_gpu_flag_beats_env_and_config(monkeypatch) -> None:
    monkeypatch.setenv("AIAOMR_GPU", "0")

    backend, info = compute.select_device(_config("cuda"), no_gpu=True)

    assert backend is None
    assert info.device == "cpu" and info.reason == compute.REASON_DISABLED
    assert info.requested == "cpu"


@pytest.mark.parametrize("value", ["0", "false", "no", "off", "OFF", " 0 "])
def test_env_gpu_zero_disables_backend(monkeypatch, value: str) -> None:
    monkeypatch.setenv("AIAOMR_GPU", value)

    backend, info = compute.select_device(_config("auto"))

    assert backend is None
    assert info.device == "cpu" and info.reason == compute.REASON_DISABLED


def test_config_cpu_disables_backend(monkeypatch) -> None:
    _visible(monkeypatch)

    backend, info = compute.select_device(_config("cpu"))

    assert backend is None
    assert info.device == "cpu" and info.reason == compute.REASON_DISABLED


# --- 回落原因枚举 ------------------------------------------------------------


def test_no_visible_device_falls_back(monkeypatch) -> None:
    _visible(monkeypatch, visible=False)

    backend, info = compute.select_device(_config("auto"))

    assert backend is None
    assert info.device == "cpu" and info.reason == compute.REASON_NO_DEVICE


def test_missing_backend_falls_back(monkeypatch) -> None:
    _visible(monkeypatch)
    _backends(monkeypatch,
              lambda: (_ for _ in ()).throw(ImportError("No module named 'cupy'")))

    backend, info = compute.select_device(_config("cuda"))

    assert backend is None
    assert info.reason == compute.REASON_NO_BACKEND


def test_missing_backend_tries_next_candidate(monkeypatch) -> None:
    _visible(monkeypatch)
    _backends(monkeypatch,
              lambda: (_ for _ in ()).throw(ImportError("no cupy")),
              _FakeBackend)

    backend, info = compute.select_device(_config("auto"))

    assert isinstance(backend, _FakeBackend)
    assert info.device == "cuda"


@pytest.mark.parametrize(
    ("message", "reason"),
    [
        ("CUDA driver initialization failed", compute.REASON_INIT_FAILED),
        ("CUDA out of memory", compute.REASON_OOM),
    ],
)
def test_init_failure_and_oom_are_enumerated(monkeypatch, message: str, reason: str) -> None:
    _visible(monkeypatch)
    _backends(monkeypatch, lambda: (_ for _ in ()).throw(RuntimeError(message)))

    backend, info = compute.select_device(_config("auto"))

    assert backend is None
    assert info.device == "cpu" and info.reason == reason


def test_backend_success_reports_device_info(monkeypatch) -> None:
    _visible(monkeypatch)
    _backends(monkeypatch, _FakeBackend)

    backend, info = compute.select_device(_config("auto"))

    assert isinstance(backend, _FakeBackend)
    assert info.device == "cuda" and info.reason is None
    assert (info.backend, info.version, info.name) == ("fake", "9.9.9", "Fake GPU 0")


def test_probe_never_raises(monkeypatch) -> None:
    monkeypatch.setattr(compute, "_cuda_device_visible",
                        lambda: (_ for _ in ()).throw(RuntimeError("driver probe boom")))

    backend, info = compute.select_device(_config("auto"))

    assert backend is None and info.device == "cpu"
    assert info.reason in compute.REASONS


def test_select_device_accepts_missing_config(monkeypatch) -> None:
    _visible(monkeypatch, visible=False)

    backend, info = compute.select_device(None)

    assert backend is None and info.reason == compute.REASON_NO_DEVICE


# --- gpu_available（供 G3） --------------------------------------------------


def test_gpu_available_is_false_without_registered_backend(monkeypatch) -> None:
    """没有登记任何后端候选时恒 False（G2 语义；G3a 起默认登记 CuPy，故显式清空候选）。"""
    monkeypatch.setattr(compute, "_backend_candidates", lambda: ())

    assert compute.gpu_available() is False


def test_gpu_available_follows_visibility_and_backend(monkeypatch) -> None:
    _visible(monkeypatch)
    monkeypatch.setattr(compute, "_module_available", lambda name: name.startswith("fake"))
    _backends(monkeypatch, _FakeBackend)

    assert compute.gpu_available() is True

    monkeypatch.setenv("AIAOMR_GPU", "0")
    assert compute.gpu_available() is False


def test_gpu_available_never_raises(monkeypatch) -> None:
    monkeypatch.setattr(compute, "_cuda_device_visible",
                        lambda: (_ for _ in ()).throw(RuntimeError("boom")))

    assert compute.gpu_available() is False


# --- 懒加载 ------------------------------------------------------------------


def test_backend_modules_stay_out_of_import_chain() -> None:
    """启动链 + 一次探测都不许 import cupy/torch（GPU 依赖不许进 CLI 启动链）。"""
    code = (
        "import sys\n"
        "import aiaomr.cli.run\n"
        "from aiaomr.kernel.config import load_config\n"
        "from aiaomr.score.locate import compute\n"
        "from aiaomr.score.locate.compute import select_device\n"
        "before = ('cupy' in sys.modules, 'torch' in sys.modules)\n"
        "_, info = select_device(load_config('deepseek_flash'))\n"
        "after = ('cupy' in sys.modules, 'torch' in sys.modules)\n"
        "print('lazy', before, after, info.device)\n"
    )
    env = dict(os.environ)
    env["AIAOMR_GPU"] = "0"
    env["PYTHONPATH"] = str(ROOT / "src") + os.pathsep + env.get("PYTHONPATH", "")
    result = subprocess.run(
        [sys.executable, "-c", code], cwd=str(ROOT), capture_output=True,
        text=True, timeout=180, env=env,
    )

    assert result.returncode == 0, result.stderr[-800:]
    assert result.stdout.strip() == "lazy (False, False) (False, False) cpu"


def test_config_rejects_unknown_compute_device() -> None:
    with pytest.raises(ConfigError) as excinfo:
        load_config("deepseek_flash", overrides={"compute.device": "gpu"})
    assert "compute.device" in str(excinfo.value)


def test_device_info_is_frozen_plain_data() -> None:
    info = compute.DeviceInfo(requested="auto", device="cpu", reason=compute.REASON_NO_DEVICE)

    assert (info.requested, info.device, info.backend, info.version, info.reason) == (
        "auto", "cpu", None, None, "no_device")
    with pytest.raises(FrozenInstanceError):
        info.device = "cuda"
