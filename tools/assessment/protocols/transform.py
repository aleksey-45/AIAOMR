"""扰动/OOD 输入生成：只从 ``assessment/`` 原图派生，固定种子，不修改原图。

每个 condition 都是对原图的确定性像素变换；所有输出写到调用方指定的
``build/tmp/c3/...`` 目录。噪声使用 ``numpy.random.default_rng``，种子由
``SEED + unit + page + condition`` 经 sha256 派生；同环境同参数重复生成字节一致。
"""
from __future__ import annotations

import hashlib
import io
from pathlib import Path
from typing import Any

import numpy as np
from PIL import Image, ImageEnhance, ImageOps

try:  # 脚本方式运行时同目录可见
    from common import SEED, sha256_file
except ImportError:  # pragma: no cover - 包方式导入
    from .common import SEED, sha256_file


# 固定条件表（顺序稳定，写进结果与文档）。geometry_preserving=True 时像素坐标系不变，
 # staff truth（坐标级）仍可对拍；False 时只评 measure 内容指标（与像素坐标无关）。
CONDITIONS: list[dict[str, Any]] = [
    {"name": "baseline", "family": "baseline", "geometry_preserving": True,
     "description": "原图输入（不重编码，直接使用 assessment 原图）", "params": {}},
    {"name": "scale_070", "family": "scale", "geometry_preserving": False,
     "description": "整页缩放 0.70x（LANCZOS）", "params": {"scale": 0.70}},
    {"name": "scale_085", "family": "scale", "geometry_preserving": False,
     "description": "整页缩放 0.85x（LANCZOS）", "params": {"scale": 0.85}},
    {"name": "scale_115", "family": "scale", "geometry_preserving": False,
     "description": "整页缩放 1.15x（LANCZOS）", "params": {"scale": 1.15}},
    {"name": "scale_140", "family": "scale", "geometry_preserving": False,
     "description": "整页缩放 1.40x（LANCZOS）", "params": {"scale": 1.40}},
    {"name": "rotate_p2deg", "family": "rotation", "geometry_preserving": False,
     "description": "绕中心旋转 +2°（BICUBIC，不扩边，边缘用原图 border 中位色填充）",
     "params": {"angle": 2.0}},
    {"name": "rotate_m2deg", "family": "rotation", "geometry_preserving": False,
     "description": "绕中心旋转 -2°（BICUBIC，不扩边，边缘用原图 border 中位色填充）",
     "params": {"angle": -2.0}},
    {"name": "brightness_m10", "family": "photometric", "geometry_preserving": True,
     "description": "亮度 ×0.90（PIL Brightness，alpha 不变）", "params": {"factor": 0.90}},
    {"name": "brightness_p10", "family": "photometric", "geometry_preserving": True,
     "description": "亮度 ×1.10（PIL Brightness，alpha 不变）", "params": {"factor": 1.10}},
    {"name": "contrast_m10", "family": "photometric", "geometry_preserving": True,
     "description": "对比度 ×0.90（PIL Contrast 围绕均值，alpha 不变）", "params": {"factor": 0.90}},
    {"name": "contrast_p10", "family": "photometric", "geometry_preserving": True,
     "description": "对比度 ×1.10（PIL Contrast 围绕均值，alpha 不变）", "params": {"factor": 1.10}},
    {"name": "noise_sigma8", "family": "noise", "geometry_preserving": True,
     "description": "RGB 加性高斯噪声 σ=8（固定种子，逐页独立）", "params": {"sigma": 8.0}},
    {"name": "noise_sigma15", "family": "noise", "geometry_preserving": True,
     "description": "RGB 加性高斯噪声 σ=15（固定种子，逐页独立）", "params": {"sigma": 15.0}},
    {"name": "crop_in_2px", "family": "crop", "geometry_preserving": False,
     "description": "四边各裁去 2px（尺寸 -4px）", "params": {"crop_in_px": 2}},
    {"name": "crop_out_2px", "family": "crop", "geometry_preserving": False,
     "description": "四边各扩 2px（尺寸 +4px，用原图 border 中位色填充）",
     "params": {"crop_out_px": 2}},
    {"name": "shift_x_p8", "family": "translation", "geometry_preserving": False,
     "description": "内容整体右移 8px（尺寸不变，边缘用 border 中位色填充）",
     "params": {"dx": 8, "dy": 0}},
    {"name": "shift_y_p8", "family": "translation", "geometry_preserving": False,
     "description": "内容整体下移 8px（尺寸不变，边缘用 border 中位色填充）",
     "params": {"dx": 0, "dy": 8}},
    {"name": "jpeg_q80", "family": "compression", "geometry_preserving": True,
     "description": "JPEG 重编码 quality=80（RGB；输入为 .jpg）", "params": {"quality": 80}},
    {"name": "jpeg_q50", "family": "compression", "geometry_preserving": True,
     "description": "JPEG 重编码 quality=50（RGB；输入为 .jpg）", "params": {"quality": 50}},
    {"name": "screenshot_070_q70", "family": "compression", "geometry_preserving": False,
     "description": "模拟截图压缩：0.70x 缩放 → JPEG q70 → 解码 → 放大回原尺寸（PNG 输出）",
     "params": {"scale": 0.70, "quality": 70}},
]

CONDITION_BY_NAME: dict[str, dict[str, Any]] = {item["name"]: item for item in CONDITIONS}
ALL_CONDITION_NAMES: tuple[str, ...] = tuple(item["name"] for item in CONDITIONS)
PHOTOMETRIC_CONDITION_NAMES: tuple[str, ...] = tuple(
    item["name"] for item in CONDITIONS
    if item["family"] in ("baseline", "photometric", "noise", "compression")
    and item["geometry_preserving"])


def select_conditions(names: list[str] | tuple[str, ...] | None = None) -> list[dict[str, Any]]:
    if names is None or list(names) == ["all"]:
        return list(CONDITIONS)
    selected: list[dict[str, Any]] = []
    for name in names:
        if name not in CONDITION_BY_NAME:
            raise KeyError(f"unknown condition: {name}")
        selected.append(CONDITION_BY_NAME[name])
    return selected


def _has_alpha(image: Image.Image) -> bool:
    return image.mode in ("RGBA", "LA")


def _border_fill(image: Image.Image) -> int | tuple[int, ...]:
    """原图四边 1px 的逐通道中位色：用于旋转/平移/扩边的填边，避免纯白假边。"""
    rgb = image.convert("RGB")
    arr = np.asarray(rgb)
    border = np.concatenate(
        [arr[0, :, :], arr[-1, :, :], arr[:, 0, :], arr[:, -1, :]], axis=0)
    fill = np.median(border, axis=0).round().astype(int)
    return tuple(int(value) for value in fill)


def _with_alpha_fill(fill_rgb: tuple[int, int, int], image: Image.Image) -> tuple[int, ...]:
    if _has_alpha(image):
        return (*fill_rgb, 255)
    return fill_rgb


def _split_alpha(image: Image.Image) -> tuple[Image.Image, Image.Image | None]:
    if _has_alpha(image):
        rgba = image.convert("RGBA")
        return rgba.convert("RGB"), rgba.getchannel("A")
    return image.convert("RGB"), None


def _merge_alpha(rgb: Image.Image, alpha: Image.Image | None,
                 original_mode: str) -> Image.Image:
    if alpha is not None:
        return Image.merge("RGBA", (*rgb.split(), alpha))
    if original_mode == "L":
        return rgb.convert("L")
    return rgb


def _noise_seed(seed: int, unit_id: str, page_index: int, condition_name: str) -> int:
    material = f"{seed}|{unit_id}|{page_index}|{condition_name}".encode("utf-8")
    return int.from_bytes(hashlib.sha256(material).digest()[:8], "little")


def _to_jpeg_bytes(image: Image.Image, quality: int) -> bytes:
    buffer = io.BytesIO()
    rgb = image.convert("RGB")
    rgb.save(buffer, format="JPEG", quality=int(quality))
    return buffer.getvalue()


def apply_condition(image: Image.Image, condition: dict[str, Any], *,
                    seed: int = SEED, unit_id: str = "", page_index: int = 0
                    ) -> tuple[Image.Image, str]:
    """对单页应用一个 condition；返回 (PIL image, output suffix)。"""
    name = str(condition["name"])
    params = condition.get("params") or {}
    family = str(condition["family"])
    original_mode = image.mode
    if name == "baseline":
        return image.copy(), ".png"

    if family == "scale":
        width, height = image.size
        scale = float(params["scale"])
        resized = image.resize(
            (max(1, round(width * scale)), max(1, round(height * scale))),
            Image.Resampling.LANCZOS)
        return resized, ".png"

    if family == "rotation":
        fill_rgb = _border_fill(image)
        fill = _with_alpha_fill(fill_rgb, image)
        rotated = image.rotate(float(params["angle"]), resample=Image.Resampling.BICUBIC,
                               expand=False, fillcolor=fill)
        return rotated, ".png"

    if family == "photometric":
        rgb, alpha = _split_alpha(image)
        factor = float(params["factor"])
        if name.startswith("brightness"):
            changed = ImageEnhance.Brightness(rgb).enhance(factor)
        else:
            changed = ImageEnhance.Contrast(rgb).enhance(factor)
        return _merge_alpha(changed, alpha, original_mode), ".png"

    if family == "noise":
        sigma = float(params["sigma"])
        arr = np.asarray(image)
        rng = np.random.default_rng(_noise_seed(seed, unit_id, page_index, name))
        if arr.ndim == 2:
            noise = rng.standard_normal(arr.shape, dtype=np.float32) * sigma
            noisy = np.clip(arr.astype(np.float32) + noise, 0.0, 255.0).round().astype(np.uint8)
        else:
            noise = rng.standard_normal((*arr.shape[:2], 3), dtype=np.float32) * sigma
            noisy = arr.copy()
            noisy[..., :3] = np.clip(
                arr[..., :3].astype(np.float32) + noise, 0.0, 255.0).round().astype(np.uint8)
        return Image.fromarray(noisy), ".png"

    if family == "crop" and "crop_in_px" in params:
        pixels = int(params["crop_in_px"])
        width, height = image.size
        if width <= 2 * pixels or height <= 2 * pixels:
            raise ValueError(f"image too small for crop_in_{pixels}px: {width}x{height}")
        return image.crop((pixels, pixels, width - pixels, height - pixels)), ".png"

    if family == "crop" and "crop_out_px" in params:
        pixels = int(params["crop_out_px"])
        fill = _with_alpha_fill(_border_fill(image), image)
        return ImageOps.expand(image, border=pixels, fill=fill), ".png"

    if family == "translation":
        dx = int(params["dx"])
        dy = int(params["dy"])
        # 整数像素平移用数组切片（不重采样、无插值），比仿射变换快且内容逐像素保持。
        arr = np.asarray(image)
        height, width = arr.shape[:2]
        fill_rgb = _border_fill(image)
        if arr.ndim == 2:
            border = np.concatenate([arr[0, :], arr[-1, :], arr[:, 0], arr[:, -1]])
            fill = int(np.median(border))
            out = np.full_like(arr, fill)
        else:
            out = np.empty_like(arr)
            out[..., :3] = fill_rgb
            if arr.shape[2] == 4:
                out[..., 3] = 255
        sx0, sy0 = max(0, -dx), max(0, -dy)
        ex0, ey0 = min(width, width - dx), min(height, height - dy)
        if ex0 > sx0 and ey0 > sy0:
            out[sy0 + dy:ey0 + dy, sx0 + dx:ex0 + dx] = arr[sy0:ey0, sx0:ex0]
        return Image.fromarray(out), ".png"

    if name.startswith("jpeg_q"):
        quality = int(params["quality"])
        data = _to_jpeg_bytes(image, quality)
        decoded = Image.open(io.BytesIO(data))
        decoded.load()
        return decoded.copy(), ".jpg"

    if family == "compression" and name.startswith("screenshot_"):
        scale = float(params["scale"])
        quality = int(params["quality"])
        width, height = image.size
        small = image.convert("RGB").resize(
            (max(1, round(width * scale)), max(1, round(height * scale))),
            Image.Resampling.LANCZOS)
        data = _to_jpeg_bytes(small, quality)
        decoded = Image.open(io.BytesIO(data))
        decoded.load()
        restored = decoded.convert("RGB").resize((width, height), Image.Resampling.LANCZOS)
        return restored, ".png"

    raise ValueError(f"unsupported condition: {name}")


def generate_condition_inputs(unit: Any, condition_name: str, dest_dir: Path, *,
                              seed: int = SEED) -> dict[str, Any]:
    """为 unit 生成某 condition 的输入文件；baseline 直接引用原图（不复制、不重编码）。"""
    condition = CONDITION_BY_NAME[condition_name]
    source_images: list[Path] = list(unit.images)
    records: list[dict[str, Any]] = []
    if condition_name == "baseline":
        for image in source_images:
            with Image.open(image) as opened:
                size = opened.size
                mode = opened.mode
            records.append({
                "source": _display_source(image),
                "source_sha256": sha256_file(image),
                "output": _display_source(image),
                "output_sha256": sha256_file(image),
                "width": size[0], "height": size[1], "mode": mode,
            })
        return {
            "condition": condition_name,
            "description": condition["description"],
            "family": condition["family"],
            "geometry_preserving": condition["geometry_preserving"],
            "inputs": records,
            "images": [str(path) for path in source_images],
            "dest_dir": None,
        }

    dest = Path(dest_dir)
    if dest.exists():
        # 只清理本次 condition 的输出目录；调用方保证 dest 在 build/tmp/c3 下。
        for child in dest.iterdir():
            if child.is_file():
                child.unlink()
    dest.mkdir(parents=True, exist_ok=True)
    output_images: list[str] = []
    for page_index, image_path in enumerate(source_images):
        before = sha256_file(image_path)
        with Image.open(image_path) as opened:
            opened.load()
            if condition_name.startswith("jpeg_q"):
                # 直接写一份 JPEG（单次编码）；解码后的像素与 PNG 容器等价，但保留真实 JPEG 输入路径。
                suffix = ".jpg"
                output_path = dest / f"page_{page_index + 1:03d}{suffix}"
                output_path.write_bytes(_to_jpeg_bytes(
                    opened, int(condition["params"]["quality"])))
            else:
                transformed, suffix = apply_condition(
                    opened, condition, seed=seed, unit_id=unit.unit_id,
                    page_index=page_index)
                output_path = dest / f"page_{page_index + 1:03d}{suffix}"
                transformed.save(output_path, format="PNG")
        after = sha256_file(image_path)
        if before != after:
            raise RuntimeError(f"source image mutated during perturbation: {image_path}")
        with Image.open(output_path) as check:
            size = check.size
            mode = check.mode
        records.append({
            "source": _display_source(image_path),
            "source_sha256": before,
            "output": _relative_output(output_path),
            "output_sha256": sha256_file(output_path),
            "width": size[0], "height": size[1], "mode": mode,
        })
        output_images.append(str(output_path))
    return {
        "condition": condition_name,
        "description": condition["description"],
        "family": condition["family"],
        "geometry_preserving": condition["geometry_preserving"],
        "inputs": records,
        "images": output_images,
        "dest_dir": _relative_output(dest),
    }


def _display_source(path: Path) -> str:
    try:
        return Path(path).resolve().relative_to(Path(__file__).resolve().parents[3]).as_posix()
    except ValueError:
        return str(path)


def _relative_output(path: Path) -> str:
    try:
        return Path(path).resolve().relative_to(Path(__file__).resolve().parents[3]).as_posix()
    except ValueError:
        return str(path)


__all__ = [
    "ALL_CONDITION_NAMES", "CONDITIONS", "CONDITION_BY_NAME",
    "PHOTOMETRIC_CONDITION_NAMES", "apply_condition", "generate_condition_inputs",
    "select_conditions",
]
