"""合成退化语料（计划 T5 的 A/B 集）：从干净 class-3 页生成干扰样本并对比画像特征。

只读产品行为：本工具只造数据、算特征，不接入 pipeline。产物默认写
`out/tmp/degraded/`（不入库），manifest 里记每个变体的参数、画像特征变化与 locate 下游统计。

用法（仓库根）：
    .venv/Scripts/python.exe tools/make_degraded_corpus.py
    .venv/Scripts/python.exe tools/make_degraded_corpus.py --variant jpeg_q25,tilt_2_5deg
    .venv/Scripts/python.exe tools/make_degraded_corpus.py --source <页码> --no-locate

退化类型（与计划 T5 一一对应）：JPEG 压缩 / 倾斜 / 彩色条 / 低分辨率 / 扫描噪点 / 播放器 UI 覆盖。
画像特征：分辨率、模糊（Laplacian 方差）、噪点（中值滤波残差标准差）、倾斜（近水平长线中位角）、
彩色覆盖比例（RGB 通道差 > 40，口径同 R-04）；下游统计用现有 locate 数系统/小节。
"""

from __future__ import annotations

import argparse
import io
import json
import re
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SOURCES = (
    "out/p1/NIGHT DANCER/input/1.png",
    "tests/fixtures/staff/gallery/export/page01.png",
)
DEFAULT_OUT = ROOT / "out" / "tmp" / "degraded"
SEED = 20261108
#: R-04 的彩度口径：RGB 通道差 > 40 视为彩色覆盖物（与 score/locate/page.py 一致）。
CHROMA_MAX = 40
#: 倾斜估计只用 |角度| ≤ 10°、长度 ≥ 图像宽 10% 的深色近水平线（实测两页干净图 0°、
#: 倾斜 2.5° 后约 −3°，见 out/tmp/degraded/report.md）。
SKEW_MAX_DEG = 10.0
SKEW_MIN_LENGTH_RATIO = 0.10
SKEW_INK_CUT = 128
SKEW_VOTES = 120

VARIANTS: dict[str, dict] = {
    "jpeg_q15": {"kind": "jpeg", "quality": 15},
    "tilt_2_5deg": {"kind": "tilt", "degrees": 2.5},
    "color_bars": {"kind": "color_bars"},
    "low_res_20pct": {"kind": "low_res", "scale": 0.20},
    "scan_noise": {"kind": "scan_noise", "sigma": 25.0, "salt": 0.001},
    "player_ui": {"kind": "player_ui"},
}


def _slug(text: str) -> str:
    return re.sub(r"[^A-Za-z0-9]+", "_", text).strip("_") or "page"


def make_jpeg(image: Image.Image, quality: int) -> Image.Image:
    buffer = io.BytesIO()
    image.convert("RGB").save(buffer, format="JPEG", quality=quality)
    buffer.seek(0)
    return Image.open(buffer).convert("RGB")


def make_tilt(image: Image.Image, degrees: float) -> Image.Image:
    return image.convert("RGB").rotate(degrees, resample=Image.BICUBIC, expand=True,
                                       fillcolor="white")


def _overlay(image: Image.Image, boxes: list[tuple[tuple[int, int, int, int], tuple, int]]) -> Image.Image:
    """半透明彩色矩形覆盖（彩色条/播放器 UI 共用）。"""
    canvas = image.convert("RGBA")
    layer = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    draw = ImageDraw.Draw(layer)
    for box, color, alpha in boxes:
        draw.rectangle(box, fill=(*color, alpha))
    return Image.alpha_composite(canvas, layer).convert("RGB")


def make_color_bars(image: Image.Image) -> Image.Image:
    width, height = image.size
    bars = [
        ((0, int(height * 0.40), width, int(height * 0.43)), (146, 184, 196), 150),
        ((0, int(height * 0.76), width, int(height * 0.78)), (235, 150, 70), 140),
    ]
    return _overlay(image, bars)


def make_low_res(image: Image.Image, scale: float) -> Image.Image:
    small = image.convert("RGB").resize(
        (max(1, int(image.width * scale)), max(1, int(image.height * scale))), Image.BILINEAR)
    return small


def make_scan_noise(image: Image.Image, sigma: float, salt: float, rng: np.random.Generator) -> Image.Image:
    """扫描噪点：按亮度加高斯噪声 + 椒盐（三通道同加，避免混进"彩色覆盖"特征）。"""
    array = np.asarray(image.convert("RGB"), dtype=np.float32)
    noise = rng.normal(0.0, sigma, array.shape[:2])[:, :, None]
    noisy = array + noise
    speckle = rng.random(array.shape[:2])[:, :, None]
    noisy = np.where(speckle < salt, 0.0, noisy)
    noisy = np.where(speckle > 1.0 - salt, 255.0, noisy)
    return Image.fromarray(np.clip(noisy, 0, 255).astype(np.uint8))


def make_player_ui(image: Image.Image) -> Image.Image:
    width, height = image.size
    panel = int(height * 0.10)
    boxes = [
        ((0, height - panel, width, height), (20, 20, 20), 170),
        ((0, height - int(height * 0.045), width, height - int(height * 0.041)),
         (146, 184, 196), 220),
        ((int(width * 0.02), height - int(height * 0.045), int(width * 0.30),
          height - int(height * 0.041)), (235, 70, 70), 230),
    ]
    result = _overlay(image, boxes)
    draw = ImageDraw.Draw(result)
    radius = int(height * 0.018)
    center = (int(width * 0.92), height - int(height * 0.05))
    draw.ellipse((center[0] - radius, center[1] - radius,
                  center[0] + radius, center[1] + radius), fill=(230, 230, 230))
    return result


def apply_variant(image: Image.Image, spec: dict, rng: np.random.Generator) -> Image.Image:
    kind = spec["kind"]
    if kind == "jpeg":
        return make_jpeg(image, int(spec["quality"]))
    if kind == "tilt":
        return make_tilt(image, float(spec["degrees"]))
    if kind == "color_bars":
        return make_color_bars(image)
    if kind == "low_res":
        return make_low_res(image, float(spec["scale"]))
    if kind == "scan_noise":
        return make_scan_noise(image, float(spec["sigma"]), float(spec["salt"]), rng)
    if kind == "player_ui":
        return make_player_ui(image)
    raise ValueError(f"未知退化类型：{kind}")


def _skew_degrees(gray: np.ndarray) -> float:
    """深色近水平长线的中位角（Hough）；没有可用的线就返回 0.0。"""
    ink = (gray < SKEW_INK_CUT).astype(np.uint8) * 255
    lines = cv2.HoughLinesP(ink, 1, np.pi / 180, threshold=SKEW_VOTES,
                            minLineLength=max(50, int(gray.shape[1] * SKEW_MIN_LENGTH_RATIO)),
                            maxLineGap=20)
    if lines is None:
        return 0.0
    angles = []
    for x1, y1, x2, y2 in lines.reshape(-1, 4):
        angle = float(np.degrees(np.arctan2(y2 - y1, x2 - x1)))
        if abs(angle) <= SKEW_MAX_DEG or abs(abs(angle) - 180.0) <= SKEW_MAX_DEG:
            angles.append(angle if abs(angle) <= 90 else angle - 180.0)
    return round(float(np.median(angles)), 2) if angles else 0.0


def profile_features(image: Image.Image) -> dict:
    """零成本画像特征（不调模型、不落盘）；数值口径写进报告表头。"""
    rgb = np.asarray(image.convert("RGB"))
    gray_u8 = np.asarray(image.convert("L"), dtype=np.uint8)
    gray = gray_u8.astype(np.float32)
    denoised = cv2.medianBlur(gray_u8, 3).astype(np.float32)
    residual = gray - denoised
    return {
        "resolutionMp": round(image.width * image.height / 1e6, 3),
        "width": image.width,
        "height": image.height,
        "sharpnessLaplacianVar": round(float(cv2.Laplacian(denoised, cv2.CV_32F).var()), 1),
        "rawLaplacianVar": round(float(cv2.Laplacian(gray, cv2.CV_32F).var()), 1),
        "noiseResidualStd": round(float(residual.std()), 2),
        "skewDeg": _skew_degrees(gray_u8),
        "colorRatio": round(float((np.ptp(rgb, axis=2) > CHROMA_MAX).mean()), 4),
    }


def locate_stats(path: Path) -> dict:
    """现有 locate 的下游统计：系统数、小节数、deg；失败记错误不中断。"""
    from aiaomr.score.locate.page import locate

    try:
        pageset, _images = locate([str(path)], 3)
    except Exception as exc:  # noqa: BLE001 - 工具只做统计，单页失败不影响其他变体
        return {"error": f"{type(exc).__name__}: {exc}"}
    systems = [system for page in pageset.pages for system in page.systems]
    return {
        "systems": len(systems),
        "measures": sum(len(system.measures) for system in systems),
        "emptySystems": sum(1 for system in systems if not system.measures),
        "deg": round(float(pageset.degGlobal), 2),
    }


def _delta(clean: dict, degraded: dict) -> dict:
    delta = {}
    for key in ("resolutionMp", "sharpnessLaplacianVar", "noiseResidualStd", "colorRatio"):
        delta[key] = round(degraded[key] - clean[key], 3)
    delta["skewDeg"] = degraded["skewDeg"]
    return delta


def run(sources: list[str], out_root: Path, variants: list[str], seed: int,
        do_locate: bool) -> dict:
    entries = []
    for source_index, raw_source in enumerate(sources):
        source = Path(raw_source)
        if not source.exists():
            entries.append({"source": raw_source, "error": "源图不存在"})
            continue
        clean_image = Image.open(source).convert("RGB")
        source_dir = out_root / _slug(source.parent.name + "_" + source.stem)
        clean_features = profile_features(clean_image)
        clean_entry = {
            "source": str(source),
            "variant": "clean",
            "params": {},
            "out": None,
            "clean": clean_features,
            "degraded": clean_features,
            "locate": locate_stats(source) if do_locate else {"skipped": True},
        }
        entries.append(clean_entry)
        source_dir.mkdir(parents=True, exist_ok=True)
        for stale in source_dir.glob("*.png"):
            if stale.stem not in variants:
                stale.unlink()  # 清掉上一次运行留下的旧变体，保证 manifest 与目录一致
        for variant_index, name in enumerate(variants):
            spec = VARIANTS[name]
            rng = np.random.default_rng(seed + source_index * 1000 + variant_index)
            degraded = apply_variant(clean_image, spec, rng)
            path = source_dir / f"{name}.png"
            path.parent.mkdir(parents=True, exist_ok=True)
            degraded.save(path)
            features = profile_features(degraded)
            entry = {
                "source": str(source),
                "variant": name,
                "params": spec,
                "out": str(path.relative_to(ROOT)) if path.is_relative_to(ROOT) else str(path),
                "clean": clean_features,
                "degraded": features,
                "delta": _delta(clean_features, features),
                "locate": locate_stats(path) if do_locate else {"skipped": True},
            }
            entries.append(entry)
            print(f"[degraded] {source.name} {name}: mp={features['resolutionMp']} "
                  f"sharpness={features['sharpnessLaplacianVar']} skew={features['skewDeg']} "
                  f"color={features['colorRatio']} locate={entry['locate']}")
    manifest = {"seed": seed, "variants": variants, "sources": sources, "entries": entries}
    out_root.mkdir(parents=True, exist_ok=True)
    (out_root / "manifest.json").write_text(
        json.dumps(manifest, ensure_ascii=False, indent=1), encoding="utf-8")
    return manifest


def summary_table(entries: list[dict]) -> str:
    header = ("| 源 | 变体 | 分辨率 MP | 清晰度(Laplacian) | 噪点 std | 倾斜° | 彩色比例 "
              "| systems | measures | deg |")
    lines = [header, "|" + "---|" * 11]
    for entry in entries:
        if entry.get("error"):
            lines.append(f"| {entry['source']} | — | — | — | — | — | — | — | — | {entry['error']} |")
            continue
        degraded = entry["degraded"]
        locate = entry["locate"]
        locate_cells = (f"{locate.get('systems', '—')} | {locate.get('measures', '—')} "
                        f"| {locate.get('deg', '—')}")
        lines.append(
            f"| {Path(entry['source']).name} | {entry['variant']} "
            f"| {degraded['resolutionMp']} | {degraded['sharpnessLaplacianVar']} "
            f"| {degraded['noiseResidualStd']} | {degraded['skewDeg']} "
            f"| {degraded['colorRatio']} | {locate_cells} |")
    return "\n".join(lines)


def write_report(out_root: Path, manifest: dict) -> Path:
    """把 manifest 汇总成人读报告（`out/tmp/degraded/report.md`），供 A/B 与路由设计引用。"""
    lines = [
        "# 合成退化集（计划 T5 的 A/B 输入）",
        "",
        "干净源页：" + "、".join(f"`{Path(item).name}`" for item in manifest["sources"]),
        "",
        "退化类型：" + "、".join(f"`{name}`" for name in manifest["variants"]),
        "",
        "画像特征口径：分辨率 MP、清晰度 = 中值滤波后 Laplacian 方差（越大越清晰）、"
        "噪点 = 灰度中值滤波残差标准差、倾斜° = 深色近水平长线中位角、"
        "彩色比例 = RGB 通道差 > 40 的像素占比（R-04 口径）。"
        "下游统计用现有 `score/locate/page.py::locate` 的系统数/小节数。",
        "",
        "复现：`.venv/Scripts/python.exe tools/make_degraded_corpus.py`（固定 seed="
        f"{manifest['seed']}，输出 `out/tmp/degraded/`，产物不入库）。",
        "",
        "## 特征变化（每行 = 源页 × 变体；clean 行是该源页基线）",
        "",
        summary_table(manifest["entries"]),
        "",
        "## 对路由设计的直接含义（T5 用）",
        "",
        "- `tilt_2_5deg` / `low_res_20pct` 会让现有 locate **0 系统**：默认管线直接失败，"
        "路由必须给出 `normalize.tilt` / `normalize.lowres` 或 `locate.lowres_retry`；"
        "这两个变体的特征是 `skewDeg` 明显非 0 或 `resolutionMp < 1.6`，零成本可判。",
        "- `color_bars` / `player_ui` 让 `colorRatio` 从 ~0.0005 升到 0.02/0.004，但 locate 仍然正常："
        "这是\"有干扰但可读\"类，路由只需保守默认，不需要换管线（避免误伤）。",
        "- `jpeg_q15` / `scan_noise` 主要压低 `sharpnessLaplacianVar`、抬高 `noiseResidualStd`，"
        "locate 仍正常；这类应优先 `read.hybrid` 或保持默认，不必整首倒退模型。",
        "- 干净页 `skewDeg=0`、`colorRatio<0.001`、`resolutionMp>1.6`：可作为\"干净短路\"判据的起点"
        "（T1 `PageProfile` 落地后以其阈值为准）。",
        "",
    ]
    path = out_root / "report.md"
    path.write_text("\n".join(lines), encoding="utf-8")
    return path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", action="append", help="干净页路径，可重复；默认 ND 第 1 页 + gallery 第 1 页")
    parser.add_argument("--out", default=str(DEFAULT_OUT), help="输出目录（默认 out/tmp/degraded）")
    parser.add_argument("--variant", default=",".join(VARIANTS), help="逗号分隔的退化类型")
    parser.add_argument("--seed", type=int, default=SEED)
    parser.add_argument("--no-locate", action="store_true", help="跳过 locate 下游统计")
    args = parser.parse_args(argv)
    variants = [name.strip() for name in args.variant.split(",") if name.strip()]
    unknown = [name for name in variants if name not in VARIANTS]
    if unknown:
        parser.error(f"未知退化类型：{unknown}；可选 {sorted(VARIANTS)}")
    sources = args.source or [str(ROOT / path) for path in DEFAULT_SOURCES]
    manifest = run(sources, Path(args.out), variants, args.seed, not args.no_locate)
    report = write_report(Path(args.out), manifest)
    print(summary_table(manifest["entries"]))
    print(f"\nreport: {report}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
