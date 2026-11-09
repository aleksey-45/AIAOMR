"""GPU 符头批量 NCC 后端（G3a，spec §1.8）：im2col + cuBLAS GEMM 分子、fp64 积分图分母、
`_COND_STD` 近零方差过滤、阈值 + 稀疏邻域最大值（复刻 `head_scan._local_maxima_sparse`）。

只做后端与纯函数，不接线读管线（G3b）；cupy 只在函数内懒 import（模块顶层只标准库+numpy）。
"""

from __future__ import annotations

import importlib.util
import os
import shutil
from dataclasses import dataclass
from typing import Any

import numpy as np

#: GPU 候选条件数下限：窗口内灰度标准差（0=白纸，1=纯黑）低于它不产出候选。
#: 近零方差窗口的 NCC 分母趋零，视频压缩噪声/纯色 UI 的微小起伏会被放大成假峰
#: （class-5 打上花火页 1 实测）；CPU 路径不读该值，其同类假峰由下游 accept 前置闸门过滤。
_COND_STD = 0.02


class GpuBackendError(RuntimeError):
    """GPU 后端失败基类；调用方（G3b）据此回落 CPU，不打断主链路（spec §1.8）。"""


class GpuUnavailable(GpuBackendError):
    """无可用后端 / 缺包 / 初始化失败 / 运行中 CUDA 错误。"""


class GpuOOM(GpuBackendError):
    """显存不足：该 band 及后续 band 回落 CPU。"""


class GpuBadPayload(GpuBackendError):
    """peak payload 校验失败（box/window/template_count 不符）→ reason=bad_payload。"""


@dataclass(frozen=True)
class BasePeaks:
    """GPU 稀疏 peak（pickle 友好，G3b 塞进 worker payload；不落盘、不进 pageset）。

    `box` 是 band ROI 在页图坐标系的左上角；`y`/`x` 是模板左上角在 ROI 内的坐标。
    """

    box: tuple[int, int]
    window: int
    template_count: int
    template_index: np.ndarray
    y: np.ndarray
    x: np.ndarray
    score: np.ndarray
    borderline: np.ndarray

    def of(self, index: int) -> tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray]:
        """某模板的 `(y, x, score, borderline)`；返回顺序即 CPU row-major 顺序。"""
        selected = self.template_index == index
        return self.y[selected], self.x[selected], self.score[selected], self.borderline[selected]


def _env_disabled() -> bool:
    value = os.environ.get("AIAOMR_GPU")
    return value is not None and value.strip().lower() in {"0", "false", "no", "off"}


def _device_visible() -> bool:
    """驱动/设备可见：`nvidia-smi` 存在且没被 `CUDA_VISIBLE_DEVICES` 屏蔽。"""
    visible = os.environ.get("CUDA_VISIBLE_DEVICES")
    if visible is not None and visible.strip().lower() in {"", "-1", "none"}:
        return False
    return shutil.which("nvidia-smi") is not None


def _cupy_installed() -> bool:
    try:
        return importlib.util.find_spec("cupy") is not None
    except (ImportError, ValueError):
        return False


def available() -> bool:
    """是否有可用 GPU 后端（廉价探测：不 import cupy，不建 context；失败一律 False）。"""
    try:
        return not _env_disabled() and _device_visible() and _cupy_installed()
    except Exception:  # noqa: BLE001 - 只回答布尔，不许抛
        return False


_cupy_module: Any = None
_backend_singleton: "CuPyBackend | None" = None


def _context() -> Any:
    """懒建单例 CuPy context（进程内只建一次）；缺包抛 ImportError，其余抛 GpuUnavailable。"""
    global _cupy_module
    if _cupy_module is not None:
        return _cupy_module
    import cupy  # noqa: PLC0415 - 懒加载：不得进入 CLI 启动链（spec §1.8）

    try:
        cupy.cuda.Device(0).use()
        cupy.zeros(2, dtype=cupy.float32)
    except Exception as exc:  # noqa: BLE001 - 驱动/设备/显存问题都回落
        raise GpuUnavailable(f"CUDA 初始化失败: {exc}") from exc
    _cupy_module = cupy
    return _cupy_module


def _is_oom(exc: BaseException) -> bool:
    return isinstance(exc, MemoryError) or "out of memory" in str(exc).lower() \
        or "OutOfMemory" in type(exc).__name__


def _plan(cp: Any, band: np.ndarray, tpl_list: list) -> dict[str, Any]:
    """按 exact shape 分组：零填充权重（K, 模板顺序）、模板统计量、valid 区域尺寸。"""
    shapes = [tuple(int(v) for v in tpl.shape) for _filled, tpl, _floor in tpl_list]
    bucket_h, bucket_w = max(shape[0] for shape in shapes), max(shape[1] for shape in shapes)
    weight = np.zeros((len(tpl_list), bucket_h * bucket_w), np.float32)
    means = np.zeros(len(tpl_list), np.float64)
    norms = np.zeros(len(tpl_list), np.float64)
    for index, (_filled, tpl, _floor) in enumerate(tpl_list):
        for row in range(tpl.shape[0]):  # 按桶行距打包零填充模板（GEMM 的 K 维展开）
            weight[index, row * bucket_w: row * bucket_w + tpl.shape[1]] = tpl[row]
        tpl64 = tpl.astype(np.float64)
        means[index] = tpl64.mean()
        norms[index] = np.sqrt(((tpl64 - means[index]) ** 2).sum())
    plans: dict[tuple[int, int], dict[str, Any]] = {}
    for shape in sorted(set(shapes)):
        height, width = shape
        plans[shape] = {
            "h": height, "w": width,
            "oh": band.shape[0] - height + 1, "ow": band.shape[1] - width + 1,
            "members": [index for index, item in enumerate(shapes) if item == shape],
            "n": height * width,
        }
    return {"weight_t": cp.asarray(weight.T.copy()), "means": means, "norms": norms,
            "shapes": shapes, "bucket": (bucket_h, bucket_w), "plans": plans}


def _numerator(cp: Any, band: np.ndarray, plan: dict[str, Any], row_block: int = 8) -> Any:
    """im2col + 一次 GEMM：返回 (模板数, H, W) 的未居中分子，按行块控显存。"""
    rows, cols = band.shape
    bucket_h, bucket_w = plan["bucket"]
    padded = cp.zeros((rows + bucket_h - 1, cols + bucket_w - 1), cp.float32)
    padded[:rows, :cols] = cp.asarray(band)
    out = cp.empty((len(plan["shapes"]), rows, cols), cp.float32)
    strides = (padded.strides[0], padded.strides[1], padded.strides[0], padded.strides[1])
    for start in range(0, rows, row_block):
        stop = min(start + row_block, rows)
        block = stop - start
        view = cp.lib.stride_tricks.as_strided(
            padded[start:], shape=(block, cols, bucket_h, bucket_w), strides=strides)
        patches = cp.ascontiguousarray(view).reshape(block * cols, bucket_h * bucket_w)
        product = patches @ plan["weight_t"]
        out[:, start:stop, :] = product.T.reshape(len(plan["shapes"]), block, cols)
        del view, patches, product
    return out


def _local_maxima(cp: Any, response: Any, points: tuple, values: Any,
                  window: int) -> tuple[tuple, Any]:
    """稀疏邻域最大值：只对阈值以上的候选点算 window×window 最大值（同 CPU 稀疏路径）。"""
    if not points[0].size:
        return points, values
    pad = window // 2
    padded = cp.pad(response, ((0, 0), (pad, pad), (pad, pad)),
                    mode="constant", constant_values=-np.inf)
    offsets_y = cp.arange(window)[None, :, None]
    offsets_x = cp.arange(window)[None, None, :]
    neighbourhood = padded[points[0][:, None, None],
                            points[1][:, None, None] + offsets_y,
                            points[2][:, None, None] + offsets_x]
    best = neighbourhood.max(axis=(1, 2))
    del padded, neighbourhood
    keep = values >= best - cp.float32(1e-6)
    return tuple(item[keep] for item in points), values[keep]


def compute_peaks(band: np.ndarray, tpl_list: list, floors: np.ndarray, window: int, *,
                  borderline_band: float = 0.002,
                  origin: tuple[int, int] = (0, 0)) -> BasePeaks:
    """批量 NCC → 稀疏 peak（与 `head_scan._local_maxima_sparse` 同口径）。

    `band` 是 ROI 的 float32 墨迹强度（0=白纸，1=纯黑）；`origin` 是 ROI 在页图坐标系的左上角
    （写进 `BasePeaks.box` 供 G3b 校验）。失败抛 `GpuUnavailable`/`GpuOOM`（G3b 捕获后该 band
    回落 CPU，不崩主链路）。
    """
    tpl_list = list(tpl_list)
    floors = np.asarray(floors, np.float32)
    if len(floors) != len(tpl_list):
        raise GpuBadPayload("floors 与模板数不一致")
    try:
        cp = _context()
    except ImportError as exc:
        raise GpuUnavailable(f"cupy 未安装: {exc}") from exc
    try:
        band = np.asarray(band, np.float32)
        plan = _plan(cp, band, tpl_list)
        num = _numerator(cp, band, plan)
        rows, cols = band.shape
        band64 = cp.asarray(band, cp.float64)
        integral_1 = cp.zeros((rows + 1, cols + 1), cp.float64)
        integral_2 = cp.zeros((rows + 1, cols + 1), cp.float64)
        integral_1[1:, 1:] = cp.cumsum(cp.cumsum(band64, axis=0), axis=1)
        integral_2[1:, 1:] = cp.cumsum(cp.cumsum(band64 * band64, axis=0), axis=1)
        found: dict[int, tuple] = {}
        for shape_plan in plan["plans"].values():
            height, width = shape_plan["h"], shape_plan["w"]
            oh, ow = shape_plan["oh"], shape_plan["ow"]
            if oh <= 0 or ow <= 0:
                continue
            members = shape_plan["members"]
            sum_1 = (integral_1[height:height + oh, width:width + ow]
                     - integral_1[0:oh, width:width + ow]
                     - integral_1[height:height + oh, 0:ow] + integral_1[0:oh, 0:ow])
            sum_2 = (integral_2[height:height + oh, width:width + ow]
                     - integral_2[0:oh, width:width + ow]
                     - integral_2[height:height + oh, 0:ow] + integral_2[0:oh, 0:ow])
            sqrt_var = cp.sqrt(cp.maximum(sum_2 - sum_1 * sum_1 / shape_plan["n"], 0.0)
                               ).astype(cp.float32)
            means = cp.asarray(plan["means"][members], cp.float32).reshape(-1, 1, 1)
            norms = cp.asarray(plan["norms"][members], cp.float32).reshape(-1, 1, 1)
            numerator = num[members, :oh, :ow]
            response = (numerator - sum_1.astype(cp.float32)[None] * means) / cp.maximum(
                sqrt_var[None] * norms, cp.float32(1e-6))
            del numerator
            floors_t = cp.asarray(floors[members], cp.float32).reshape(-1, 1, 1)
            mask = (response > floors_t) & (sqrt_var[None] > cp.float32(
                _COND_STD * np.sqrt(shape_plan["n"])))
            points = cp.nonzero(mask)
            values = response[mask]
            points, values = _local_maxima(cp, response, points, values, window)
            if values.size:
                borderline = (cp.abs(values - floors_t.reshape(-1)[points[0]])
                              <= cp.float32(borderline_band))
                index = np.stack([item.get() for item in points], axis=1)
                scores = values.get().astype(np.float32, copy=False)
                flags = borderline.get()
            else:
                index = np.zeros((0, 3), np.int64)
                scores = np.zeros(0, np.float32)
                flags = np.zeros(0, bool)
            for local, template_index in enumerate(members):
                selected = index[:, 0] == local
                found[template_index] = (index[selected, 1].astype(np.int32),
                                         index[selected, 2].astype(np.int32),
                                         scores[selected], flags[selected])
            del response, mask, points, values, sqrt_var
        del integral_1, integral_2, num
        return _collect(found, len(tpl_list), window, (int(origin[0]), int(origin[1])))
    except GpuBackendError:
        raise
    except Exception as exc:  # noqa: BLE001 - OOM/驱动错误都回落 CPU
        if _is_oom(exc):
            raise GpuOOM(f"显存不足: {exc}") from exc
        raise GpuUnavailable(f"GPU NCC 失败: {exc}") from exc


def _collect(found: dict[int, tuple], template_count: int, window: int,
             box: tuple[int, int]) -> BasePeaks:
    """按模板顺序拼 peak（= CPU `scan_band` 的模板序 × 模板内 row-major 顺序）。"""
    indices, ys, xs, scores, flags = [], [], [], [], []
    for template_index in range(template_count):
        y, x, score, border = found.get(template_index, (
            np.zeros(0, np.int32), np.zeros(0, np.int32),
            np.zeros(0, np.float32), np.zeros(0, bool)))
        indices.append(np.full(len(y), template_index, np.int16))
        ys.append(y)
        xs.append(x)
        scores.append(score)
        flags.append(border)
    return BasePeaks(
        box=box, window=int(window), template_count=template_count,
        template_index=np.concatenate(indices) if indices else np.zeros(0, np.int16),
        y=np.concatenate(ys) if ys else np.zeros(0, np.int32),
        x=np.concatenate(xs) if xs else np.zeros(0, np.int32),
        score=np.concatenate(scores) if scores else np.zeros(0, np.float32),
        borderline=np.concatenate(flags) if flags else np.zeros(0, bool),
    )


def candidates_from_peaks(peaks: BasePeaks, tpl_list: list, x0: int = 0,
                          y0: int = 0) -> list:
    """共享重建函数：稀疏 peak → 与 `scan_band` 同序的 Candidate（band=0、坐标加 x0/y0）。

    顺序 = 模板序 × 模板内 (y, x) 升序，与 CPU 完全一致；payload 校验失败抛 `GpuBadPayload`。
    """
    from .head_scan import Candidate

    tpl_list = list(tpl_list)
    if peaks.template_count != len(tpl_list):
        raise GpuBadPayload("template_count 与模板数不一致")
    if peaks.box != (int(x0), int(y0)):
        raise GpuBadPayload(f"box {peaks.box} 与 band 原点 {(int(x0), int(y0))} 不一致")
    if not (len(peaks.template_index) == len(peaks.y) == len(peaks.x)
            == len(peaks.score) == len(peaks.borderline)):
        raise GpuBadPayload("peak 数组长度不一致")
    out = []
    for template_index, (filled, template, _floor) in enumerate(tpl_list):
        height, width = template.shape
        ys, xs, scores, _flags = peaks.of(template_index)
        for y, x, score in zip(ys.tolist(), xs.tolist(), scores.tolist()):
            out.append(Candidate(
                x=float(x + (width - 1) / 2.0 + x0),
                y=float(y + (height - 1) / 2.0 + y0),
                template_width=int(width), template_height=int(height),
                filled=bool(filled), score=float(score), band=0,
            ))
    return out


def recheck_borderline(band: np.ndarray, tpl_list: list, peaks: BasePeaks, *,
                       indices: np.ndarray | None = None,
                       borderline_band: float = 0.002) -> np.ndarray:
    """用 cv2 精确重算 borderline peak 的分数（G3b 在 floor±2e-3 处钉回 CPU 数值）。

    返回与 `peaks` 等长的 float32 数组：`indices` 指定的位置换成 cv2 精确分数，其余保留
    GPU 值；`indices=None` 时只复核 `peaks.borderline` 标记过的条目（Lead 决策：默认开）。
    """
    import cv2  # noqa: PLC0415 - 只在复核时用，保持模块顶层只标准库+numpy

    band = np.asarray(band, np.float32)
    out = peaks.score.astype(np.float32, copy=True)
    if indices is None:
        indices = np.flatnonzero(peaks.borderline)
    if indices.size == 0:
        return out
    for template_index in np.unique(peaks.template_index[indices]):
        _filled, template, _floor = tpl_list[int(template_index)]
        response = cv2.matchTemplate(band, template, cv2.TM_CCOEFF_NORMED)
        chosen = indices[peaks.template_index[indices] == template_index]
        out[chosen] = response[peaks.y[chosen], peaks.x[chosen]]
    return out


class CuPyBackend:
    """单例 CuPy 后端（`compute._backend_candidates()` 的工厂产物；G3b 用它算 peaks）。"""

    name = "cupy"

    def __init__(self) -> None:
        self.version = ""
        self.device_name = ""
        self._ready = False

    def ensure_ready(self) -> None:
        """import cupy + 建单例 context + 小 NCC 自检；缺包抛 ImportError，失败抛 GpuUnavailable。"""
        if self._ready:
            return
        cp = _context()
        try:
            cp.get_default_memory_pool().set_limit(size=1536 * 2 ** 20)
        except Exception:  # noqa: BLE001 - 老版本 CuPy 没有该接口就忽略
            pass
        self.version = str(cp.__version__)
        try:
            props = cp.cuda.runtime.getDeviceProperties(0)
            name = props["name"]
            self.device_name = name.decode() if isinstance(name, (bytes, bytearray)) else str(name)
        except Exception:  # noqa: BLE001 - 设备名只用于事件，拿不到不影响使用
            self.device_name = ""
        band = np.zeros((48, 64), np.float32)
        band[10:40, 12:52] = np.linspace(0.1, 0.9, 30 * 40).reshape(30, 40)
        template = band[14:30, 20:38].copy()
        peaks = compute_peaks(band, [(True, template, 0.5)], np.array([0.5], np.float32), 3)
        if peaks.score.size == 0 or not np.isfinite(peaks.score).all() or peaks.score.max() < 0.9:
            raise GpuUnavailable("GPU NCC 自检失败")
        self._ready = True

    def compute_peaks(self, band: np.ndarray, tpl_list: list, floors: np.ndarray,
                      window: int) -> BasePeaks:
        """同模块 `compute_peaks`（单例入口；G3b 通过 backend 调用）。"""
        return compute_peaks(band, tpl_list, floors, window)


def create_backend() -> CuPyBackend:
    """后端工厂（`compute._backend_candidates()` 登记）：建单例并跑一次自检。"""
    global _backend_singleton
    if _backend_singleton is None:
        _backend_singleton = CuPyBackend()
    _backend_singleton.ensure_ready()
    return _backend_singleton


__all__ = ["BasePeaks", "CuPyBackend", "GpuBackendError", "GpuBadPayload", "GpuOOM",
           "GpuUnavailable", "available", "candidates_from_peaks", "compute_peaks",
           "create_backend", "recheck_borderline"]
