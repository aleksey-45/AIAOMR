"""一次性探针：五线谱符头的"模板匹配"到底该怎么做（检测 + 分类 + 陷阱实测）。

**已冻结**（2026-10-28）：结论已沉淀进 `docs/template-matching.md` 与产品代码，本脚本只为复跑
文档里的数字而保留；不随产品代码演进，不拆文件、不进入任何调用链。
**不是产品代码，不进 `src/`，没有任何调用方。** 唯一的用途是给 `docs/template-matching.md`
提供可复跑的数字。设计原则：

1. **离线**：只读仓库里的 fixture 和一份外部字体（可选），不发网络请求；
2. **只用白名单依赖**：numpy / opencv-python-headless / Pillow，不引新包；
3. **判据全部以 deg 为单位**（`spec-v3.md` R-03），代码里不出现绝对像素常量；
4. **确定性**：同一份输入跑两次输出完全一样（无随机数、无时间戳进 stdout）。

跑法（仓库根目录）：

    .venv/Scripts/python.exe scripts/template_spike.py             # 全量，约 1 分钟
    .venv/Scripts/python.exe scripts/template_spike.py --quick     # 只扫一档模板高度
    .venv/Scripts/python.exe scripts/template_spike.py --no-font   # 跳过外部字体实验

输出：stdout 是 markdown 表（可直接贴进文档）；`out/tmp/template_spike.json` 是全部原始数字。

样本：`tests/fixtures/staff/`（NIGHT DANCER 第 1 页系统 1–5，deg = 35.5，15 个小节盒 / 51 个音）
通过 `tests/fixtures/staff.py::load_cases()` 读入。

实验分六组：

- **A 主表**：解析几何模板（椭圆/环）+ `TM_CCOEFF_NORMED`，扫描"阈值 × 模板尺寸"。
- **B 假阳性来自哪**：>阈值的峰有多少、落在哪些位置、空白小节盒里的最高分是多少。
- **C 方案对比**：纯 NCC / +形状校验 / +符干 / +抹谱线 / 本页自举 medoid 模板 / 二值图。
- **D 分类**：`legacy/geometry/fixtures-heads/` 的 28 个真图样本，本页自举 medoid + NCC 留一法。
- **E 字体**：Bravura（OFL）合成模板与解析模板的响应对比——只回答"值不值得依赖外部字体"。
- **F 陷阱**：常数模板、同尺寸退化、0/1 patch。

符号语义一律不碰：检测只交位置、尺寸、实心空心、模板分（`spec-v3.md` R-12）。脚本里出现的
音高换算**只为了跟 manifest 的真值比召回**，不是几何层的职责（SP-06）。
"""

from __future__ import annotations

import argparse
import json
import math
import sys
import time
from collections import Counter
from pathlib import Path

import cv2
import numpy as np
from PIL import Image

REPO = Path(__file__).resolve().parents[1]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))

from tests.fixtures.staff import load_cases  # noqa: E402

# ---------------------------------------------------------------- 判据常量（全是 deg 的倍数）
BAND_PAD_DEG = 2.5          # spec-v3 §5.2：搜索带 = 五线谱上下各 2.5 格
GRID_TOL_HALF = 0.35        # 候选中心偏离"线/间"位置超过 0.35 个半格就丢
NMS_WIN_DEG = 0.60          # 局部极大的邻域窗口（一个符头的横向尺度）
NMS_X_DEG = 0.80            # 贪心去重的横向最小间距
TEMPLATE_PAD_DEG = 0.10     # 模板画布在符头外接框外再留的背景环
HOLLOW_RING_DEG = 0.15      # 空心符头环壁厚度
STEM_RUN_DEG = 1.50         # "这个符头有符干"要求的最短竖直连续墨迹
LINE_BLANK_DEG = 0.06       # 抹谱线时上下各抹多少格
NORM_W, NORM_H = 24, 16     # 分类时的归一化画布（legacy 同值，见 legacy spec-staff 参数表）

# 形状校验（`out/tmp/proto_staff_nd.py:91-107` 的口径）：模板窗口内的墨量与墨迹外接框占比
SHAPE_FILL_RANGE = (0.30, 0.88)
SHAPE_BBOX_MIN = 0.60

HEADS_DIR = REPO / "legacy" / "geometry" / "fixtures-heads"
OUT_JSON = REPO / "out" / "tmp" / "template_spike.json"
BRAVURA = Path(
    r"E:\Bass Guitar\AIAOMR\tools\gpverify\node_modules\@coderline\alphatab"
    r"\dist\font\Bravura.otf"
)

# 分组只用于"实心符头 / 空心符头 / 非符头"三分类，取自 fixtures-heads/manifest.json 的 classes。
FILLED_CLASSES = ("filled_stem", "beamed_1", "beamed_2", "dot_on_note")
HOLLOW_CLASSES = ("hollow_stem", "hollow_no_stem")
REST_CLASSES = ("rest_whole", "rest_half", "rest_quarter", "rest_eighth", "dot_on_rest")


# ================================================================ 基础工具


def ink_of(gray: np.ndarray) -> np.ndarray:
    """灰度 → 墨迹密度（0 = 白纸，1 = 全黑）。"""
    return (255.0 - gray.astype(np.float32)) / 255.0


def dark_of(gray: np.ndarray, threshold: int = 128) -> np.ndarray:
    """灰度 → 二值墨迹（和 legacy 一样用 `<128` 判墨）。"""
    return (gray < threshold).astype(np.uint8)


def ellipse_template(
    deg: float,
    w_deg: float,
    h_deg: float,
    hollow: bool,
    angle: float,
    supersample: int = 1,
    ring_deg: float = HOLLOW_RING_DEG,
) -> np.ndarray:
    """解析几何符头模板：一个旋转椭圆，空心的再把内椭圆挖掉。

    画布在椭圆外接框外留 `TEMPLATE_PAD_DEG` 的背景环——**不留环的模板会退化成"墨迹密度探测器"**：
    `TM_CCOEFF_NORMED` 减掉均值以后背景像素是负权重，正是它们惩罚"这里是墨不是纸"。

    `supersample > 1` 时先在 ss 倍画布上画再按面积平均缩下来，得到真正的抗锯齿边缘
    （`cv2.LINE_AA` 在 float32 图上被忽略，实测两条路径逐字节相同，所以只能自己超采样）。
    """
    pad = max(2, int(round(TEMPLATE_PAD_DEG * deg)))
    tw = max(6, int(round(w_deg * deg)))
    th = max(6, int(round(h_deg * deg)))
    ss = max(1, int(supersample))
    big_w, big_h = (tw + 2 * pad) * ss, (th + 2 * pad) * ss
    big = np.zeros((big_h, big_w), np.float32)
    center = (big_w // 2, big_h // 2)
    axes = (max(2, tw // 2) * ss, max(2, th // 2) * ss)
    cv2.ellipse(big, center, axes, angle, 0, 360, 1.0, -1)
    if hollow:
        ring = max(1, int(round(ring_deg * deg))) * ss
        inner = (max(1, axes[0] - ring), max(1, axes[1] - ring))
        cv2.ellipse(big, center, inner, angle, 0, 360, 0.0, -1)
    if ss == 1:
        return big
    return cv2.resize(big, (tw + 2 * pad, th + 2 * pad), interpolation=cv2.INTER_AREA)


def norm_canvas(patch_dark: np.ndarray, norm_w: int = NORM_W, norm_h: int = NORM_H) -> np.ndarray:
    """把一块墨迹裁到外接框、缩放到固定画布（照抄 `legacy/geometry/staff/templates.py:29-41`）。"""
    mask = patch_dark.astype(bool)
    ys, xs = np.nonzero(mask)
    if ys.size == 0:
        return np.zeros((norm_h, norm_w), np.uint8)
    crop = mask[ys.min() : ys.max() + 1, xs.min() : xs.max() + 1].astype(np.uint8) * 255
    resized = cv2.resize(crop, (norm_w, norm_h), interpolation=cv2.INTER_AREA)
    return (resized > 127).astype(np.uint8) * 255


def ncc(a: np.ndarray, b: np.ndarray) -> float:
    """两张同尺寸图的归一化互相关；尺寸不一致时返回 NaN。"""
    if a.shape != b.shape:
        return float("nan")
    result = cv2.matchTemplate(a.astype(np.float32), b.astype(np.float32), cv2.TM_CCOEFF_NORMED)
    return float(result[0, 0])


# ================================================================ 音高换算（只用于比召回）
# 这一步不是几何层的职责（spec-v3 §2.11 SP-06）。写死只是为了把"检出的线/间位置"翻成
# manifest 里那种发声音高，好和真值做多重集比对。

_SEMI = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}
_SHARP_ORDER = "FCGDAEB"
_FLAT_ORDER = "BEADGCF"
_MAJOR_SHARPS = {"C": 0, "G": 1, "D": 2, "A": 3, "E": 4, "B": 5, "F#": 6, "C#": 7}
_MAJOR_FLATS = {"F": 1, "Bb": 2, "Eb": 3, "Ab": 4, "Db": 5, "Gb": 6, "Cb": 7}


def _key_letters(key: str) -> dict[str, int]:
    """调名 → {字母: ±1}。只处理大调，够本 fixture（BbMajor，2 个降号）用。"""
    name = key[:-5] if key.endswith("Major") else key
    if name in _MAJOR_SHARPS:
        return {letter: +1 for letter in _SHARP_ORDER[: _MAJOR_SHARPS[name]]}
    if name in _MAJOR_FLATS:
        return {letter: -1 for letter in _FLAT_ORDER[: _MAJOR_FLATS[name]]}
    return {}


def written_from_step(step: int, key: str) -> int:
    """底线往上第 step 个"线/间"位置 → 书写音高（MIDI）。第 0 步 = 书写 G2 = 43（SP-03）。"""
    total = 4 + step
    letter = "CDEFGAB"[total % 7]
    octave = 2 + total // 7
    return (octave + 1) * 12 + _SEMI[letter] + _key_letters(key).get(letter, 0)


# ================================================================ 搜索带与检测


def _band(case, left_mode: str) -> tuple[np.ndarray, tuple[int, int, int, int]]:
    """搜索带：五条谱线上下各 2.5 格，左右界按 R-12。"""
    deg = float(case.deg)
    height, width = case.arr.shape
    lines = np.asarray(case.system.staffLines, dtype=np.float64)
    y0 = int(math.floor(max(0.0, lines[0] - BAND_PAD_DEG * deg)))
    y1 = int(math.ceil(min(float(height), lines[-1] + BAND_PAD_DEG * deg)))
    left = case.system.headerX0 if left_mode == "headerX0" else case.system.headerX1
    x0 = max(0, int(round(left)))
    x1 = min(width, int(round(max(box.x1 for box in case.system.measures))))
    return case.arr[y0:y1, x0:x1], (y0, y1, x0, x1)


def prepare(case, left_mode: str) -> dict:
    """裁出搜索带，并把几何量都算好（坐标全是裁片坐标系）。"""
    deg = float(case.deg)
    gray_band, window = _band(case, left_mode)
    lines = np.asarray(case.system.staffLines, dtype=np.float64)
    grid = np.array([lines[0] + k * deg / 2.0 for k in range(-5, 14)], dtype=np.float64)
    # 第 j 个网格位置相对底线是第几步：底线在第 8 个半格处（5 条线跨 4 格）
    steps = np.array([8 - k for k in range(-5, 14)], dtype=np.int64)
    return {
        "case": case,
        "deg": deg,
        "ink": ink_of(gray_band),
        "dark": dark_of(gray_band),
        "page": case.arr,                # 整幅裁片灰度（形状校验要用到带外的一圈）
        "window": window,
        "lines": lines,
        "grid": grid,
        "steps": steps,
        "boxes": list(case.system.measures),
        "key": case.key_signatures[0].key if case.key_signatures else "CMajor",
        "offset": (0, 0),
    }


def with_blank_lines(prep: dict) -> dict:
    """把已知谱线位置整行抹成白——用来量"抹线"对穿线符头的伤害。"""
    out = dict(prep)
    ink = prep["ink"].copy()
    dark = prep["dark"].copy()
    half = max(1, int(round(LINE_BLANK_DEG * prep["deg"])))
    y0, _y1, _x0, _x1 = prep["window"]
    for line in prep["lines"]:
        row = int(round(line)) - y0
        ink[max(0, row - half) : row + half + 1, :] = 0.0
        dark[max(0, row - half) : row + half + 1, :] = 0
    out["ink"], out["dark"] = ink, dark
    return out


def peak_pixels(score_map: np.ndarray, threshold: float, deg: float) -> tuple[np.ndarray, np.ndarray]:
    """阈值 → 局部极大。返回 ((n,2) 像素坐标, (n,) 分数)。"""
    win = max(3, int(round(NMS_WIN_DEG * deg)) | 1)
    local_max = cv2.dilate(score_map, np.ones((win, win), np.float32))
    mask = (score_map >= local_max - 1e-6) & (score_map > threshold)
    ys, xs = np.nonzero(mask)
    if xs.size == 0:
        return np.zeros((0, 2), np.int64), np.zeros(0, np.float32)
    return np.stack([xs, ys], axis=1), score_map[ys, xs]


def detections(prep: dict, maps: dict[str, np.ndarray], threshold: float, *,
               shape_check: bool = False, stem_check: bool = False) -> dict:
    """每类一张 score map → 候选列表 + 候选空间每一级的数量。"""
    deg = prep["deg"]
    y0, _y1, x0, _x1 = prep["window"]
    off_x, off_y = prep["offset"]
    classes = sorted(maps)
    best = np.maximum.reduce([maps[c] for c in classes])
    above = int(np.sum(best > threshold))
    pixels, scores = peak_pixels(best, threshold, deg)

    # 线/间网格约束：候选中心必须落在某条线或某个间的 ±0.35 半格内
    half = deg / 2.0
    cx = pixels[:, 0].astype(np.float64) + x0 + off_x
    cy = pixels[:, 1].astype(np.float64) + y0 + off_y
    grid = prep["grid"]
    idx = np.rint((cy - grid[0]) / half).astype(np.int64)
    ok = (idx >= 0) & (idx < grid.size)
    snapped = grid[np.clip(idx, 0, grid.size - 1)]
    ok &= np.abs(cy - snapped) <= GRID_TOL_HALF * half
    grid_kept = int(ok.sum())

    kept: list[dict] = []
    killed = Counter()
    if grid_kept:
        scores_by_class = np.stack([maps[c][pixels[:, 1], pixels[:, 0]] for c in classes])
        cls_at = np.argmax(scores_by_class, axis=0)
        for i in np.argsort(-scores):
            if not ok[i]:
                continue
            cand = {
                "x": float(cx[i]),
                "y": float(snapped[i]),
                "step": int(prep["steps"][idx[i]]),
                "score": float(scores[i]),
                "cls": classes[int(cls_at[i])],
            }
            if not all(abs(cand["x"] - other["x"]) > NMS_X_DEG * deg for other in kept):
                killed["x_dedup"] += 1
                continue
            if shape_check and not shape_ok(prep, cand):
                killed["shape"] += 1
                continue
            if stem_check and not _has_stem(prep, cand["x"], cand["y"]):
                killed["stem"] += 1
                continue
            kept.append(cand)
    return {"kept": kept, "above": above, "raw_peaks": int(pixels.shape[0]),
            "grid_kept": grid_kept, "killed": dict(killed)}


def shape_ok(prep: dict, cand: dict) -> bool:
    """模板窗口内的形状校验：墨量占比在 0.30–0.88，墨迹外接框高/宽各 ≥ 0.6 个窗口。

    这一步存在的理由是实测出来的：横梁是"实心粗斜条"，解析椭圆模板在它上面能拿到接近 1.0 的
    NCC；但横梁的墨迹外接框在窗口高度方向只占 ~0.35，一眼就和符头不一样。

    **窗口从整幅裁片上切，不从搜索带上切**：R-12 的 ±2.5 格是给候选"中心"的，窗口还要再往外
    半个模板高，贴着带边界切会把加线上的符头（中心在 2 格处）判成越界。
    """
    tw, th = prep["offset"][0] * 2, prep["offset"][1] * 2
    px = int(round(cand["x"])) - tw // 2
    py = int(round(cand["y"])) - th // 2
    page = prep["page"]
    height, width = page.shape
    if px < 0 or py < 0 or px + tw > width or py + th > height:
        return False
    patch = page[py : py + th, px : px + tw] < 128
    fill = float(patch.mean())
    if not (SHAPE_FILL_RANGE[0] <= fill <= SHAPE_FILL_RANGE[1]):
        return False
    rows = int((patch.sum(axis=1) > 0).sum())
    cols = int((patch.sum(axis=0) > 0).sum())
    return rows / th >= SHAPE_BBOX_MIN and cols / tw >= SHAPE_BBOX_MIN


def _has_stem(prep: dict, cx: float, cy: float) -> bool:
    """符头两侧 0.5 格外侧有没有足够长的竖直连续墨迹（印刷小节号、符头碎片没有）。"""
    deg = prep["deg"]
    y0, _y1, x0, _x1 = prep["window"]
    band = prep["dark"]
    height, width = band.shape
    px = int(round(cx)) - x0
    py = int(round(cy)) - y0
    need = max(4, int(round(STEM_RUN_DEG * deg)))
    for side in (-1, 1):
        col = px + side * int(round(0.5 * deg))
        if not (0 <= col < width):
            continue
        seg = band[:, max(0, col - 1) : min(width, col + 2)].max(axis=1) > 0
        up = down = 0
        k = py
        while 0 <= k < height and seg[k]:
            up += 1
            k -= 1
        k = min(height - 1, py + 1)
        while 0 <= k < height and seg[k]:
            down += 1
            k += 1
        if up + down >= need:
            return True
    return False


def score_case(prep: dict, kept: list[dict]) -> dict:
    """候选 → 逐小节多重集比对（口径和 `out/tmp/proto_staff_nd.py` 一致，便于对照）。"""
    case = prep["case"]
    key = prep["key"]
    transpose = int(case.clef_transpose)
    per_box: dict[int, list[int]] = {box.index: [] for box in prep["boxes"]}
    for cand in kept:
        # written = 书写音高；sounding = written + clefTranspose（GP 贝斯惯例 −12，§3.2）
        sounding = written_from_step(cand["step"], key) + transpose
        for box in prep["boxes"]:
            if box.x0 <= cand["x"] < box.x1:
                per_box[box.index].append(sounding)
                break
    expected = {m.index: list(m.pitches) for m in case.measures}
    stat = {"hit": 0, "exp": 0, "got": 0, "blank_fp": 0, "exact": 0, "boxes": 0}
    for box in prep["boxes"]:
        exp = sorted(expected.get(box.index, []))
        got = sorted(per_box[box.index])
        stat["hit"] += sum((Counter(got) & Counter(exp)).values())
        stat["exp"] += len(exp)
        stat["got"] += len(got)
        stat["boxes"] += 1
        stat["exact"] += int(got == exp)
        if not exp:
            stat["blank_fp"] += len(got)
    return stat


def make_map(prep: dict, size: tuple[float, float], angles: list[float],
             supersample: int = 1, binary_band: bool = False,
             templates: dict[str, np.ndarray] | None = None) -> dict[str, np.ndarray]:
    """每类模板把多角度的匹配图按像素取最大，合成一张。"""
    deg = prep["deg"]
    image = prep["dark"].astype(np.float32) if binary_band else prep["ink"]
    if templates is not None:
        maps = {}
        for name, tpl in templates.items():
            res = cv2.matchTemplate(image, tpl, cv2.TM_CCOEFF_NORMED)
            maps[name] = np.nan_to_num(res, nan=-1.0, posinf=-1.0, neginf=-1.0)
        first = templates[sorted(templates)[0]]
        prep["offset"] = (first.shape[1] // 2, first.shape[0] // 2)
        return maps
    maps = {}
    for hollow in (False, True):
        name = "hollow" if hollow else "filled"
        best = None
        for angle in angles:
            tpl = ellipse_template(deg, size[0], size[1], hollow, angle, supersample)
            res = cv2.matchTemplate(image, tpl, cv2.TM_CCOEFF_NORMED)
            res = np.nan_to_num(res, nan=-1.0, posinf=-1.0, neginf=-1.0)
            best = res if best is None else np.maximum(best, res)
        maps[name] = best
    tpl = ellipse_template(deg, size[0], size[1], False, 0.0)
    prep["offset"] = (tpl.shape[1] // 2, tpl.shape[0] // 2)
    return maps


def compute_frames(preps, size, angles, *, supersample: int = 1, binary_band: bool = False,
                   blank_lines: bool = False, templates=None) -> list[tuple[dict, dict]]:
    """先把每个系统的 score map 算好，后面所有"后处理变体"共用，省掉重复的 matchTemplate。"""
    frames = []
    for prep in preps:
        work = with_blank_lines(prep) if blank_lines else prep
        maps = make_map(work, size, angles, supersample, binary_band, templates)
        frames.append((work, maps))
    return frames


def evaluate(frames, threshold: float, *, shape_check: bool = False,
             stem_check: bool = False) -> dict:
    """在一批预算好的 score map 上跑一遍后处理，汇总到整页。"""
    agg = {"hit": 0, "exp": 0, "got": 0, "blank_fp": 0, "exact": 0, "boxes": 0,
           "above": 0, "raw_peaks": 0, "grid_kept": 0}
    killed = Counter()
    per_system = []
    for prep, maps in frames:
        found = detections(prep, maps, threshold, shape_check=shape_check,
                           stem_check=stem_check)
        stat = score_case(prep, found["kept"])
        for name in ("hit", "exp", "got", "blank_fp", "exact", "boxes"):
            agg[name] += stat[name]
        for name in ("above", "raw_peaks", "grid_kept"):
            agg[name] += found[name]
        killed.update(found["killed"])
        per_system.append({"name": prep["case"].name,
                           "above": found["above"], "raw_peaks": found["raw_peaks"],
                           "grid_kept": found["grid_kept"], "kept": len(found["kept"]),
                           **stat})
    agg["killed"] = dict(killed)
    return {"agg": agg, "per_system": per_system}


# ================================================================ 本页自举模板（两遍法）


def cut_window(prep: dict, cand: dict) -> np.ndarray | None:
    """按模板窗口在候选处切一块原图墨迹（float 0..1），越界返回 None。"""
    tw, th = prep["offset"][0] * 2, prep["offset"][1] * 2
    y0, _y1, x0, _x1 = prep["window"]
    px = int(round(cand["x"])) - x0 - tw // 2
    py = int(round(cand["y"])) - y0 - th // 2
    ink = prep["ink"]
    if px < 0 or py < 0 or px + tw > ink.shape[1] or py + th > ink.shape[0]:
        return None
    return np.ascontiguousarray(ink[py : py + th, px : px + tw])


def medoid_float(patches: list[np.ndarray]) -> np.ndarray | None:
    """与同类其它候选平均 NCC 最高的那一块（和 legacy `HeadTemplates.bootstrap` 同一定义）。"""
    if not patches:
        return None
    if len(patches) == 1:
        return patches[0]
    best, best_mean = patches[0], -1.0
    for i, patch in enumerate(patches):
        scores = [ncc(patch, other) for j, other in enumerate(patches) if j != i]
        mean = float(np.nanmean(scores)) if scores else 1.0
        if mean > best_mean:
            best, best_mean = patch, mean
    return best


def bootstrap_page_templates(frames, threshold: float, seeds_per_class: int = 8) -> tuple[dict, dict]:
    """第一遍：解析模板 + 形状校验拿种子；第二遍：用种子自举的 medoid 模板反向扫描。

    种子按 NCC 做确定性的二聚类（初始中心 = 第一个种子 + 与它最不像的种子），得到
    "实心符头"和"空心符头"两块模板——这一步**只用图，不碰任何语义**，符合 R-12。
    """
    seeds: list[np.ndarray] = []
    for prep, maps in frames:
        found = detections(prep, maps, threshold, shape_check=True)
        ranked = sorted(found["kept"], key=lambda c: -c["score"])
        for cand in ranked[:seeds_per_class]:
            patch = cut_window(prep, cand)
            if patch is not None and float(patch.std()) > 1e-3:
                seeds.append(patch)
    if not seeds:
        return {}, {"seeds": 0}
    first = seeds[0]
    second = min(seeds, key=lambda p: ncc(first, p))
    for _ in range(5):
        groups: dict[int, list[np.ndarray]] = {0: [], 1: []}
        for patch in seeds:
            groups[0 if ncc(first, patch) >= ncc(second, patch) else 1].append(patch)
        if not groups[0] or not groups[1]:
            break
        first, second = medoid_float(groups[0]), medoid_float(groups[1])
    sizes = {0: len(groups[0]), 1: len(groups[1])}
    return {"t0": first, "t1": second}, {"seeds": len(seeds), "cluster_sizes": sizes}


# ================================================================ 真图符头几何 / 分类样本


def load_head_samples() -> list[dict]:
    manifest = json.loads((HEADS_DIR / "manifest.json").read_text(encoding="utf-8"))
    out = []
    for sample in manifest["samples"]:
        gray = np.asarray(Image.open(HEADS_DIR / sample["file"]).convert("L"))
        out.append({"file": sample["file"], "cls": sample["class"], "gray": gray,
                    "deg": float(sample["deg"])})
    return out


def measure_head_geometry() -> dict:
    """量真图实心符头的尺寸与倾角——模板的尺寸/角度该由这些量决定，不是拍脑袋。

    尺寸：先按 0.3 格腐蚀把谱线、符干、横梁腐蚀掉，取"符头核"连通域的外接框，
    再把腐蚀吃掉的 (k−1) 像素加回去；倾角：在核的像素质心上算二阶矩
    `θ = ½·atan2(2μ11, μ20−μ02)`，并用合成椭圆标定这套量法的误差。
    """
    manifest = json.loads((HEADS_DIR / "manifest.json").read_text(encoding="utf-8"))
    widths, heights, angles = [], [], []
    for sample in manifest["samples"]:
        if sample["class"] not in FILLED_CLASSES:
            continue
        gray = np.asarray(Image.open(HEADS_DIR / sample["file"]).convert("L"))
        deg = float(sample["deg"])
        dark = dark_of(gray)
        k = max(3, int(round(0.30 * deg)) | 1)
        core = cv2.erode(dark, np.ones((k, k), np.uint8))
        count, labels, stats, _ = cv2.connectedComponentsWithStats(core, connectivity=8)
        if count < 2:
            continue
        # 只认"符头核"量级的连通域：横梁（连梁裁片带进来的长条）、符干、附点都按尺寸剔掉
        best_area, best_label = 0, 0
        for label in range(1, count):
            _x, _y, w, h, area = (int(v) for v in stats[label])
            if not (0.55 <= (w + k - 1) / deg <= 1.9 and 0.30 <= (h + k - 1) / deg <= 1.4):
                continue
            if area > best_area:
                best_area, best_label = area, label
        if best_label == 0:
            continue
        ys, xs = np.nonzero(labels == best_label)
        (x, y, w, h) = (int(v) for v in stats[best_label][:4])
        widths.append((w + k - 1) / deg)
        heights.append((h + k - 1) / deg)
        angles.append(_moment_angle(xs.astype(np.float64), ys.astype(np.float64)))
    return {
        "n": len(widths),
        "w_deg_median": float(np.median(widths)),
        "h_deg_median": float(np.median(heights)),
        "aspect_median": float(np.median([w / max(1e-6, h) for w, h in zip(widths, heights)])),
        "angle_median": float(np.median(angles)),
        "angle_range": [float(np.min(angles)), float(np.max(angles))],
        "orientation_error_deg": _orientation_error(),
        "w_deg_all": [round(float(v), 2) for v in widths],
        "h_deg_all": [round(float(v), 2) for v in heights],
        "angle_all": [round(float(v), 1) for v in angles],
    }


def _moment_angle(xs: np.ndarray, ys: np.ndarray) -> float:
    """主轴方向（°），−90..90；对"宽而扁"的形状和椭圆一样稳。"""
    mu20 = float(np.mean((xs - xs.mean()) ** 2))
    mu02 = float(np.mean((ys - ys.mean()) ** 2))
    mu11 = float(np.mean((xs - xs.mean()) * (ys - ys.mean())))
    return float(0.5 * np.degrees(np.arctan2(2.0 * mu11, mu20 - mu02)))


def _orientation_error() -> float:
    """合成椭圆上标定这套量法的角度误差（绝对值中位数，°）。"""
    errors = []
    for true_angle in range(-40, 45, 5):
        canvas = np.zeros((160, 200), np.float32)
        cv2.ellipse(canvas, (100, 80), (24, 20), float(true_angle), 0, 360, 1.0, -1)
        core = cv2.erode((canvas > 0.5).astype(np.uint8), np.ones((7, 7), np.uint8))
        ys, xs = np.nonzero(core)
        errors.append(abs(_moment_angle(xs.astype(np.float64), ys.astype(np.float64)) - true_angle))
    return float(np.median(errors))


def _filled_head_bbox(gray: np.ndarray, deg: float) -> tuple[int, int, int, int] | None:
    """实心符头：腐蚀掉谱线/符干/横梁后，"符头核"的外接框再按腐蚀量扩回去。"""
    dark = dark_of(gray)
    k = max(3, int(round(0.30 * deg)) | 1)
    core = cv2.erode(dark, np.ones((k, k), np.uint8))
    count, _labels, stats, _ = cv2.connectedComponentsWithStats(core, connectivity=8)
    best_area, best = 0, None
    for label in range(1, count):
        x, y, w, h, area = (int(v) for v in stats[label])
        if not (0.55 <= (w + k - 1) / deg <= 1.9 and 0.30 <= (h + k - 1) / deg <= 1.4):
            continue
        if area > best_area:
            best_area, best = area, (x, y, w, h)
    if best is None:
        return None
    x, y, w, h = best
    pad = (k - 1) // 2
    return max(0, x - pad), max(0, y - pad), x + w + pad, y + h + pad


def _hollow_head_bbox(gray: np.ndarray, deg: float) -> tuple[int, int, int, int] | None:
    """空心符头：找被墨迹围住的最大空腔（不碰边框的背景连通域），按环壁厚度外扩。"""
    dark = dark_of(gray)
    background = (~dark.astype(bool)).astype(np.uint8)
    count, labels, stats, _ = cv2.connectedComponentsWithStats(background, connectivity=4)
    if count < 2:
        return None
    edge = (set(labels[0].tolist()) | set(labels[-1].tolist())
            | set(labels[:, 0].tolist()) | set(labels[:, -1].tolist()))
    ring = max(1, int(round(HOLLOW_RING_DEG * deg)))
    height, width = dark.shape
    best_area, best = 0, None
    for label in range(1, count):
        if label in edge:
            continue
        x, y, w, h, area = (int(v) for v in stats[label])
        if h < 0.25 * deg or w < 0.25 * deg:
            continue
        if not (0.4 <= w / max(1, h) <= 2.5):
            continue
        # 外扩成符头框以后必须落在符头量级内，否则那是印刷小节号里的空心、谱线间隙之类
        if not (0.7 <= (w + 2 * ring) / deg <= 1.7 and 0.5 <= (h + 2 * ring) / deg <= 1.5):
            continue
        if area > best_area:
            best_area, best = area, (x, y, w, h)
    if best is None:
        return None
    x, y, w, h = best
    return (max(0, x - ring), max(0, y - ring),
            min(width, x + w + ring), min(height, y + h + ring))


def _symbol_bbox_stripped(gray: np.ndarray) -> tuple[int, int, int, int] | None:
    """其他符号（休止、附点）：抹掉满宽谱线行后取墨迹外接框。"""
    dark = dark_of(gray)
    out = dark.copy()
    out[np.nonzero(dark.mean(axis=1) > 0.5)[0], :] = 0
    ys, xs = np.nonzero(out)
    if ys.size == 0:
        return None
    return int(xs.min()), int(ys.min()), int(xs.max()) + 1, int(ys.max()) + 1


def oracle_canvas(sample: dict) -> np.ndarray | None:
    """`oracle` 归一化：先用几何规则把符号本体裁出来，再缩放到固定画布。

    这是"候选生成 + 分类"两步拆开做的口径——legacy 的 28/28 就是在检测器已经给出的**符头框**上
    达到的，和直接把 2 倍余量的整块裁片喂分类器不是一回事。
    """
    gray, deg, cls = sample["gray"], sample["deg"], sample["cls"]
    if cls in FILLED_CLASSES:
        bbox = _filled_head_bbox(gray, deg)
    elif cls in HOLLOW_CLASSES:
        bbox = _hollow_head_bbox(gray, deg)
    else:
        bbox = _symbol_bbox_stripped(gray)
    if bbox is None:
        return None
    x0, y0, x1, y1 = bbox
    return norm_canvas(dark_of(gray)[y0:y1, x0:x1])


def patch_variant(gray: np.ndarray, variant: str) -> np.ndarray:
    """三种归一化，对应旧项目笔记里的"三种视图"（`notes-read-system.md` §三种视图）：

    - `full`：整块裁片（含谱线上下文，正是 legacy 分类器实际拿到的东西）；
    - `center`：中间 1/2 见方（裁片工具留了 2.0 倍余量，这里近似"符号本体"）；
    - `stripped`：先抹掉满宽的谱线行，再取墨迹外接框（最接近"干净的符号"）。
    """
    dark = dark_of(gray)
    if variant == "full":
        return dark
    if variant == "stripped":
        coverage = dark.mean(axis=1)
        out = dark.copy()
        out[np.nonzero(coverage > 0.5)[0], :] = 0
        return out
    height, width = dark.shape
    return dark[int(height * 0.25) : int(height * 0.75), int(width * 0.25) : int(width * 0.75)]


FILLED_PROTO = ("filled_stem",)
HOLLOW_PROTO = ("hollow_stem", "hollow_no_stem")


def classify_source(source: str, variant: str = "oracle", ncc_min: float = 0.70,
                    margin_min: float = 0.05,
                    geom: tuple[float, float, float] = (1.18, 1.00, -36.0)) -> dict:
    """同一套判定规则、同一批候选，只换**模板来自哪里**。

    规则（三分类）：先看"实心/空心"两个符头模板的最高分 `s*`；`s* < ncc_min` 判成非符头；
    两个符头模板分不开（间隔 < margin_min）就弃权；否则取高的那个。

    `source` 取 `medoid`（最纯的几类真图样本自举 medoid，留一法）、`analytic`（解析椭圆/环）、
    `font`（Bravura 合成字形，实验用）。同时报"符头样本上的均分"和"非符头样本上的最高分"，
    这两个数与阈值无关，用来判断模板本身的**区分度**。
    """
    samples = load_head_samples()
    canvases: dict[str, np.ndarray] = {}
    for sample in samples:
        if variant == "oracle":
            canvas = oracle_canvas(sample)
            if canvas is None:
                continue
            frac = float((canvas > 0).mean())
            if frac < 0.10 or frac > 0.95:  # 几何规则把框裁错了，跳过
                continue
        else:
            canvas = norm_canvas(patch_variant(sample["gray"], variant))
        canvases[sample["file"]] = canvas
    samples = [s for s in samples if s["file"] in canvases]
    font = {}
    if source == "font":
        font = bravura_templates({"filled": 0xE0A4, "hollow": 0xE0A3})
        if not font:
            return {}
    table = {name: Counter() for name in ("filled", "hollow", "other")}
    filled_scores: list[float] = []
    hollow_scores: list[float] = []
    other_scores: list[float] = []
    abstain = 0
    for sample in samples:
        test = canvases[sample["file"]]
        if source == "medoid":
            tpl_filled = bootstrap_medoid(
                [canvases[o["file"]] for o in samples
                 if o["cls"] in FILLED_PROTO and o["file"] != sample["file"]])
            tpl_hollow = bootstrap_medoid(
                [canvases[o["file"]] for o in samples
                 if o["cls"] in HOLLOW_PROTO and o["file"] != sample["file"]])
        elif source == "analytic":
            tpl_filled = norm_canvas(ellipse_template(17.0, geom[0], geom[1], False, geom[2]) > 0.5)
            tpl_hollow = norm_canvas(ellipse_template(17.0, geom[0], geom[1], True, geom[2]) > 0.5)
        else:
            tpl_filled = font.get("filled")
            tpl_hollow = font.get("hollow")
        scores = {}
        if tpl_filled is not None:
            scores["filled"] = float(ncc(test, tpl_filled))
        if tpl_hollow is not None:
            scores["hollow"] = float(ncc(test, tpl_hollow))
        if not scores:
            predicted = "ABSTAIN"
            best_score = 0.0
        else:
            ranked = sorted(scores.items(), key=lambda kv: -kv[1])
            best_name, best_score = ranked[0]
            second = ranked[1][1] if len(ranked) > 1 else 0.0
            if best_score < ncc_min:
                predicted = "other"
            elif best_score - second < margin_min:
                predicted = "ABSTAIN"
            else:
                predicted = best_name
        table[_bucket(sample["cls"])][predicted] += 1
        abstain += int(predicted == "ABSTAIN")
        truth = _bucket(sample["cls"])
        if truth == "filled":
            filled_scores.append(scores.get("filled", 0.0))
        elif truth == "hollow":
            hollow_scores.append(scores.get("hollow", 0.0))
        else:
            other_scores.append(max(scores.values()) if scores else 0.0)
    total = sum(sum(row.values()) for row in table.values())
    forced_hit = sum(table[name][name] for name in table)
    return {
        "source": source,
        "table": {name: dict(row) for name, row in table.items()},
        "total": total,
        "forced_hit": forced_hit,
        "abstain": abstain,
        "n_used": len(samples),
        "filled_score_mean": float(np.mean(filled_scores)) if filled_scores else 0.0,
        "hollow_score_mean": float(np.mean(hollow_scores)) if hollow_scores else 0.0,
        "other_score_max": float(np.max(other_scores)) if other_scores else 0.0,
    }



    """三种归一化，对应旧项目笔记里的"三种视图"（`notes-read-system.md` §三种视图）：

    - `full`：整块裁片（含谱线上下文，正是 legacy 分类器实际拿到的东西）；
    - `center`：中间 1/2 见方（裁片工具留了 2.0 倍余量，这里近似"符号本体"）；
    - `stripped`：先抹掉满宽的谱线行，再取墨迹外接框（最接近"干净的符号"）。
    """
    dark = dark_of(gray)
    if variant == "full":
        return dark
    if variant == "stripped":
        coverage = dark.mean(axis=1)
        out = dark.copy()
        out[np.nonzero(coverage > 0.5)[0], :] = 0
        return out
    height, width = dark.shape
    return dark[int(height * 0.25) : int(height * 0.75), int(width * 0.25) : int(width * 0.75)]


def bootstrap_medoid(patches: list[np.ndarray]) -> np.ndarray | None:
    """medoid = 与同类其它候选平均 NCC 最高的那个（`legacy/geometry/staff/templates.py:84-91`）。"""
    if not patches:
        return None
    if len(patches) == 1:
        return patches[0]
    best, best_mean = patches[0], -1.0
    for i, patch in enumerate(patches):
        scores = [ncc(patch, other) for j, other in enumerate(patches) if j != i]
        mean = float(np.nanmean(scores)) if scores else 1.0
        if mean > best_mean:
            best, best_mean = patch, mean
    return best


def _bucket(cls: str) -> str:
    if cls in FILLED_CLASSES:
        return "filled"
    if cls in HOLLOW_CLASSES:
        return "hollow"
    return "other"


def classify_experiment(variant: str) -> dict:
    """留一法：模板只用"其它样本"自举，考的是泛化而不是背答案。

    先做 11 类逐类判断（弃权条件沿用 legacy：最高分 < 0.70 或对次优类别领先 < 0.05），
    再把预测类别折算成"实心符头 / 空心符头 / 非符头"三桶——两套口径共用同一次打分。
    """
    samples = load_head_samples()
    canvases = {}
    failed = []
    for s in samples:
        if variant == "oracle":
            canvas = oracle_canvas(s)
            if canvas is None:
                failed.append(s["file"])
                continue
        else:
            canvas = norm_canvas(patch_variant(s["gray"], variant))
        canvases[s["file"]] = canvas
    samples = [s for s in samples if s["file"] in canvases]
    classes = sorted({s["cls"] for s in samples})
    confusion = {cls: Counter() for cls in classes}
    three = {name: Counter() for name in ("filled", "hollow", "other")}
    forced = {name: Counter() for name in ("filled", "hollow", "other")}
    abstain = 0
    margins = []
    for sample in samples:
        test = canvases[sample["file"]]
        templates = {}
        for cls in classes:
            others = [canvases[s["file"]] for s in samples
                      if s["cls"] == cls and s["file"] != sample["file"]]
            medoid = bootstrap_medoid(others)
            if medoid is not None:
                templates[cls] = medoid
        ranked = sorted(
            ((float(ncc(test, tpl)), cls) for cls, tpl in templates.items()), reverse=True
        )
        top_score, top_cls = ranked[0]
        second = ranked[1][0] if len(ranked) > 1 else 0.0
        margins.append(top_score - second)
        predicted = top_cls if top_score >= 0.70 and top_score - second >= 0.05 else "ABSTAIN"
        if predicted == "ABSTAIN":
            abstain += 1
        confusion[sample["cls"]][predicted] += 1
        three[_bucket(sample["cls"])]["ABSTAIN" if predicted == "ABSTAIN" else _bucket(predicted)] += 1
        forced[_bucket(sample["cls"])][_bucket(top_cls)] += 1
    return {
        "variant": variant,
        "classes": classes,
        "n": len(samples),
        "failed": failed,
        "confusion": {cls: dict(row) for cls, row in confusion.items()},
        "eleven_exact": int(sum(confusion[cls].get(cls, 0) for cls in classes)),
        "abstain": abstain,
        "margin_median": float(np.median(margins)),
        "three": {"total": len(samples),
                  "hit": int(sum(three[name][name] for name in three)),
                  "confusion": {name: dict(row) for name, row in three.items()}},
        "three_forced": {"total": len(samples),
                         "hit": int(sum(forced[name][name] for name in forced)),
                         "confusion": {name: dict(row) for name, row in forced.items()}},
    }


# ================================================================ 字体模板（只做实验）


def bravura_templates(chars: dict[str, int]) -> dict[str, np.ndarray]:
    """用 Bravura（OFL）渲染符头字形，归一化到和候选一样的画布。**只做实验，产品不许依赖。**"""
    if not BRAVURA.exists():
        return {}
    from PIL import ImageDraw, ImageFont

    font = ImageFont.truetype(str(BRAVURA), 200)
    out = {}
    for name, code in chars.items():
        canvas = Image.new("L", (500, 500), 255)
        ImageDraw.Draw(canvas).text((80, 80), chr(code), font=font, fill=0)
        arr = np.asarray(canvas)
        if (arr < 128).sum() == 0:
            continue
        out[name] = norm_canvas(dark_of(arr))
    return out


# ================================================================ 陷阱


def trap_zero_variance(prep: dict) -> dict:
    """常数模板：`TM_CCOEFF_NORMED` 的分母是两个标准差之积，常数模板让它变成 0/0。"""
    const = np.zeros((13, 17), np.float32)
    res = cv2.matchTemplate(prep["ink"], const, cv2.TM_CCOEFF_NORMED)
    finite = np.isfinite(res)
    return {
        "shape": [int(res.shape[0]), int(res.shape[1])],
        "nonfinite_frac": float(np.mean(~finite)),
        "max_finite": float(res[finite].max()) if finite.any() else None,
        "count_ge_099": int(np.sum(np.nan_to_num(res, nan=0.0, posinf=0.0) >= 0.99)),
    }


def trap_equal_size(prep: dict) -> dict:
    """模板和候选一样大时 matchTemplate 退化成 1×1：只剩"打分"，没有"位置"可找。"""
    tpl = ellipse_template(prep["deg"], 1.2, 1.0, False, 0.0)
    band = prep["ink"]
    res = cv2.matchTemplate(band, tpl, cv2.TM_CCOEFF_NORMED)
    y, x = 40, 40
    patch = np.ascontiguousarray(band[y : y + tpl.shape[0], x : x + tpl.shape[1]])
    equal = cv2.matchTemplate(patch, tpl, cv2.TM_CCOEFF_NORMED)
    return {
        "template_shape": [int(tpl.shape[1]), int(tpl.shape[0])],
        "band_result_shape": [int(res.shape[1]), int(res.shape[0])],
        "equal_size_result_shape": [int(equal.shape[1]), int(equal.shape[0])],
    }


def trap_one_zero_patch() -> dict:
    """旧项目 `reader/glyphs.py:24-41` 的 0/1 陷阱：0/1 掩膜走 `arr < 128` 会把所有像素当墨。"""
    by_class = {}
    for sample in load_head_samples():
        by_class.setdefault(sample["cls"], sample)
    if "filled_stem" not in by_class or "rest_quarter" not in by_class:
        return {}
    a = oracle_canvas(by_class["filled_stem"])
    b = oracle_canvas(by_class["rest_quarter"])
    if a is None or b is None:
        return {}
    correct = ncc(a, b)
    # 错误路径：0/1 掩膜再走一次 `arr < 128`，整块都被判成墨 → 归一化画布变成全黑
    mask_a = dark_of(by_class["filled_stem"]["gray"])
    broken_a = norm_canvas((mask_a < 128).astype(np.uint8) * 255)
    mask_b = dark_of(by_class["rest_quarter"]["gray"])
    broken_b = norm_canvas((mask_b < 128).astype(np.uint8) * 255)
    return {
        "correct_ncc": float(correct),
        "broken_ncc": float(ncc(broken_a, broken_b)),
        "ink_frac_correct": float((mask_a > 0).mean()),
        "ink_frac_broken": float((broken_a > 0).mean()),
        "ink_frac_broken_b": float((broken_b > 0).mean()),
    }


# ================================================================ 输出


def md_table(header: list[str], rows: list[list[str]]) -> str:
    lines = ["| " + " | ".join(header) + " |", "|" + "|".join(["---"] * len(header)) + "|"]
    lines += ["| " + " | ".join(row) + " |" for row in rows]
    return "\n".join(lines)


def pct(value: float) -> str:
    return "%.0f%%" % (100.0 * value)


def main() -> None:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8")  # 中文表要能直接贴进文档
        except AttributeError:  # pragma: no cover
            pass
    parser = argparse.ArgumentParser(description="五线谱符头模板匹配探针")
    parser.add_argument("--quick", action="store_true", help="只扫一档模板高度")
    parser.add_argument("--no-font", action="store_true", help="跳过外部字体实验")
    args = parser.parse_args()

    cases = load_cases()
    if not cases:
        print("没有 fixture：tests/fixtures/staff/manifest.json 不存在", file=sys.stderr)
        raise SystemExit(1)
    deg = float(cases[0].deg)
    exp_total = sum(len(m.pitches) for case in cases for m in case.measures)
    box_total = sum(len(case.measures) for case in cases)
    blank_total = sum(1 for case in cases for m in case.measures if not m.pitches)
    report: dict = {"deg": deg, "systems": [c.name for c in cases],
                    "expected_notes": exp_total, "boxes": box_total,
                    "blank_boxes": blank_total}

    print("# 模板匹配探针输出\n")
    print("样本：`tests/fixtures/staff/` 的 %d 个系统裁片，deg = %.1f；%d 个小节盒、%d 个期望音符，"
          "其中 %d 个盒子是空白（多小节休止）。\n"
          % (len(cases), deg, box_total, exp_total, blank_total))

    # ---------------- 0. 真图符头几何
    geom = measure_head_geometry()
    report["geometry"] = geom
    print("## 0. 真图实心符头的几何（n=%d，来自 legacy 的 12 个实心符头样本）\n" % geom["n"])
    print(md_table(
        ["量到的量", "中位数", "范围"],
        [
            ["外接框宽（deg）", "%.2f" % geom["w_deg_median"],
             "%.2f – %.2f" % (min(geom["w_deg_all"]), max(geom["w_deg_all"]))],
            ["外接框高（deg）", "%.2f" % geom["h_deg_median"],
             "%.2f – %.2f" % (min(geom["h_deg_all"]), max(geom["h_deg_all"]))],
            ["长宽比", "%.2f" % geom["aspect_median"], "—"],
            ["主轴倾角（°）", "%.1f" % geom["angle_median"],
             "%.1f – %.1f" % (geom["angle_range"][0], geom["angle_range"][1])],
        ],
    ))
    print("\n倾角用二阶矩算，在合成椭圆上的误差绝对值中位数 %.1f°。\n"
          % geom["orientation_error_deg"])

    base_w = round(geom["w_deg_median"], 2)
    base_h = round(geom["h_deg_median"], 2)
    if args.quick:
        sizes = [(round(base_w * fw, 2), base_h) for fw in (0.85, 1.0, 1.15)]
    else:
        sizes = [(round(base_w * fw, 2), round(base_h * fh, 2))
                 for fw in (0.85, 1.0, 1.15) for fh in (0.85, 1.0, 1.15)]
    a0 = int(round(geom["angle_median"]))
    angles = [a0 + d for d in (-16, -8, 0, 8, 16)]
    thresholds = [0.55, 0.60, 0.65, 0.70, 0.75, 0.80]
    report.update({"sizes": sizes, "angles": angles, "thresholds": thresholds})

    # ---------------- 1. 主表：阈值 × 模板尺寸（纯 NCC，无任何后校验）
    preps = [prepare(case, "headerX1") for case in cases]
    main_rows = {}
    band_px = 0
    elapsed = 0.0
    calls = 0
    for prep in preps:
        band_px += prep["ink"].size
        for size in sizes:
            maps: dict[str, np.ndarray] = {}
            for hollow in (False, True):
                best = None
                for angle in angles:
                    tpl = ellipse_template(prep["deg"], size[0], size[1], hollow, angle)
                    t0 = time.perf_counter()
                    res = cv2.matchTemplate(prep["ink"], tpl, cv2.TM_CCOEFF_NORMED)
                    elapsed += time.perf_counter() - t0
                    calls += 1
                    res = np.nan_to_num(res, nan=-1.0, posinf=-1.0, neginf=-1.0)
                    best = res if best is None else np.maximum(best, res)
                maps["hollow" if hollow else "filled"] = best
            tpl = ellipse_template(prep["deg"], size[0], size[1], False, 0.0)
            prep["offset"] = (tpl.shape[1] // 2, tpl.shape[0] // 2)
            for t in thresholds:
                found = detections(prep, maps, t)
                stat = score_case(prep, found["kept"])
                key = (size, t)
                row = main_rows.setdefault(key, {"hit": 0, "exp": 0, "got": 0, "blank_fp": 0,
                                                 "exact": 0, "boxes": 0, "above": 0,
                                                 "raw_peaks": 0, "grid_kept": 0})
                for name in ("hit", "exp", "got", "blank_fp", "exact", "boxes",
                             "above", "raw_peaks", "grid_kept"):
                    row[name] += stat.get(name, found.get(name, 0))
    report["scan"] = {"%sx%s@%.2f" % (s[0], s[1], t): row for (s, t), row in main_rows.items()}
    report["scan_timing"] = {"elapsed_s": round(elapsed, 3), "calls": calls, "band_px": band_px}
    rows = []
    for size in sizes:
        cells = []
        for t in thresholds:
            row = main_rows[(size, t)]
            cells.append("%s·%s·%d" % (pct(row["hit"] / max(1, exp_total)),
                                      pct(row["hit"] / max(1, row["got"])), row["blank_fp"]))
        rows.append(["%.2f – %.2f" % size] + cells)
    print("## 1. 主表：阈值 × 模板尺寸（纯 NCC，无形状/符干校验）\n")
    print("配置：左界取 headerX1（R-12）、过线/间网格、横向去重。每格三个数 = "
          "**召回 · 精确 · 空白小节误检**（召回分母 %d；精确 = 命中/检出；空白小节 = %d 个"
          "多小节休止盒）。\n" % (exp_total, blank_total))
    print(md_table(["模板宽–高（deg）"] + ["t=%.2f" % t for t in thresholds], rows))
    print("\n共 %d 次 `matchTemplate`，%.2f s，单次平均 %.1f ms（尺寸 %d × 角度 %d × 类别 2 × "
          "系统 %d；搜索带共 %.1f M 像素）。\n"
          % (calls, elapsed, 1000 * elapsed / max(1, calls), len(sizes), len(angles),
             len(cases), band_px / 1e6))

    best = None
    for size in sizes:
        for t in thresholds:
            row = main_rows[(size, t)]
            key = (row["hit"] - (row["got"] - row["hit"]), row["hit"], -row["blank_fp"])
            if best is None or key > best[0]:
                best = (key, size, t, row)
    _, best_size, best_t, best_row = best
    report["best_naive"] = {"size": list(best_size), "threshold": best_t, **best_row}
    print("纯 NCC 的工作点（按\"命中 − 未匹配\"挑）：**模板 %.2f–%.2f deg、阈值 %.2f** → "
          "召回 %s、精确 %s、空白小节误检 %d、盒子全对 %d/%d。\n"
          % (best_size[0], best_size[1], best_t, pct(best_row["hit"] / exp_total),
             pct(best_row["hit"] / max(1, best_row["got"])), best_row["blank_fp"],
             best_row["exact"], best_row["boxes"]))

    naive_frames = compute_frames(preps, best_size, angles)

    # ---------------- 2. 假阳性从哪来
    naive = evaluate(naive_frames, best_t)
    report["naive_detail"] = naive
    print("## 2. 假阳性从哪来（纯 NCC 工作点）\n")
    rows = [["%s" % s["name"], "%d" % s["above"], "%d" % s["raw_peaks"],
             "%d" % s["grid_kept"], "%d" % s["kept"],
             "%s" % pct(s["hit"] / max(1, s["got"]))] for s in naive["per_system"]]
    print(md_table(["系统", "分数>阈值像素", "局部极大", "过网格", "去重后候选", "精确"], rows))
    print()
    # 位置分布：低于底线 / 高于顶线 / 线间
    below = above = inside = 0
    top_score = {"below": 0.0, "above": 0.0}
    blank_max = []
    for prep, maps in naive_frames:
        found = detections(prep, maps, best_t)
        for cand in found["kept"]:
            if cand["step"] < 0:
                below += 1
                top_score["below"] = max(top_score["below"], cand["score"])
            elif cand["step"] > 8:
                above += 1
                top_score["above"] = max(top_score["above"], cand["score"])
            else:
                inside += 1
        best_map = np.maximum.reduce(list(maps.values()))
        off = prep["offset"]
        y0, _y1, x0, _x1 = prep["window"]
        for box in prep["boxes"]:
            if any(m.index == box.index and not m.pitches for m in prep["case"].measures):
                xa = max(0, int(round(box.x0 - x0 - off[0])))
                xb = min(best_map.shape[1], int(round(box.x1 - x0 - off[0])))
                blank_max.append(float(best_map[:, xa:xb].max()) if xb > xa else 0.0)
    report["fp_position"] = {"below": below, "above": above, "inside": inside,
                             "max_below": top_score["below"],
                             "max_above": top_score["above"],
                             "blank_box_max": blank_max}
    print("候选的纵向分布（step 0 = 底线，8 = 顶线）：线间 **%d** 个，低于底线 **%d** 个"
          "（最高分 %.3f），高于顶线 **%d** 个（最高分 %.3f）。"
          % (inside, below, top_score["below"], above, top_score["above"]))
    print("空白小节盒（多小节休止）里的最高 NCC：%s——**这就是「实心大块拿到满分」的位置**，"
          "NCC 高的地方不等于有符头。\n"
          % "、".join("%.3f" % v for v in blank_max))

    # ---------------- 3. 方案对比
    print("## 3. 方案对比（同一尺寸/阈值/网格/去重，只改后处理或模板来源）\n")
    variants = []
    variants.append(("A 纯 NCC", naive["agg"]))
    shape_run = evaluate(naive_frames, best_t, shape_check=True)
    variants.append(("B A + 形状校验", shape_run["agg"]))
    both_run = evaluate(naive_frames, best_t, shape_check=True, stem_check=True)
    variants.append(("C B + 符干校验", both_run["agg"]))
    aa_frames = compute_frames(preps, best_size, angles, supersample=4)
    aa_run = evaluate(aa_frames, best_t, shape_check=True)
    variants.append(("D B 但模板 4× 超采样抗锯齿", aa_run["agg"]))
    binary_frames = compute_frames(preps, best_size, angles, binary_band=True)
    binary_run = evaluate(binary_frames, best_t, shape_check=True)
    variants.append(("E B 但图像二值化", binary_run["agg"]))
    blank_frames = compute_frames(preps, best_size, angles, blank_lines=True)
    blank_run = evaluate(blank_frames, best_t, shape_check=True)
    variants.append(("F B 但先抹掉谱线", blank_run["agg"]))
    tpls, seed_info = bootstrap_page_templates(naive_frames, best_t)
    report["bootstrap"] = {"seeds": seed_info,
                           "shapes": {k: list(v.shape) for k, v in tpls.items()}}
    if tpls:
        boot_frames = compute_frames(preps, best_size, [], templates=tpls)
        boot_run = evaluate(boot_frames, best_t, shape_check=True)
        variants.append(("G 本页自举 medoid 模板 + 形状校验", boot_run["agg"]))
        boot_run_noshape = evaluate(boot_frames, best_t)
        variants.append(("G′ 本页自举模板，不加形状校验", boot_run_noshape["agg"]))
    report["variants"] = {label: dict(agg) for label, agg in variants}
    rows = [[label, pct(agg["hit"] / max(1, exp_total)), pct(agg["hit"] / max(1, agg["got"])),
             "%d" % agg["blank_fp"], "%d/%d" % (agg["exact"], agg["boxes"]),
             str(agg.get("killed", {}))] for label, agg in variants]
    print(md_table(["方案", "召回", "精确", "空白小节误检", "盒子全对", "被哪一级滤掉"], rows))
    print("\n（\"被哪一级滤掉\"只统计后处理扔掉的候选数。G 的模板来自第一遍 B 的 %d 个候选按 NCC 二聚类"
          "（簇大小 %s），**不需要多尺寸多角度扫描，每系统只要 2 次 matchTemplate**。）\n"
          % (seed_info.get("seeds", 0), seed_info.get("cluster_sizes")))

    # 用 C 的口径报拆分：形状校验和符干各自杀了多少
    report["killed_detail"] = {"naive": naive["agg"]["killed"],
                               "shape": shape_run["agg"]["killed"],
                               "shape_stem": both_run["agg"]["killed"]}

    # ---------------- 4. 角度数 × 成本
    print("## 4. 角度数 × 成本（模板 %.2f – %.2f deg、阈值 %.2f、纯 NCC）\n"
          % (best_size[0], best_size[1], best_t))
    angle_sets = [("按实测倾角，%d 个" % n, sorted(angles, key=lambda a: (abs(a - a0), a))[:n])
                  for n in (1, 3, 5)]
    angle_sets.append(("不按本页实测的通用集 0/−15/−30/−45", [0, -15, -30, -45]))
    angle_rows = []
    for label, picked in angle_sets:
        t0 = time.perf_counter()
        frames = compute_frames(preps, best_size, picked)
        elapsed2 = time.perf_counter() - t0
        agg = evaluate(frames, best_t)["agg"]
        angle_rows.append({"label": label, "angles": list(picked), "elapsed_s": round(elapsed2, 3),
                           **agg})
    report["angle_ablation"] = angle_rows
    print(md_table(
        ["角度策略", "角度", "召回", "精确", "空白小节误检", "耗时 s"],
        [[row["label"], " ".join("%g°" % a for a in row["angles"]),
          pct(row["hit"] / max(1, exp_total)), pct(row["hit"] / max(1, row["got"])),
          "%d" % row["blank_fp"], "%.2f" % row["elapsed_s"]] for row in angle_rows],
    ))
    print()

    # ---------------- 5. 候选空间每一级
    print("## 5. 候选空间每级剩多少（纯 NCC 工作点、5 个角度）\n")
    rows = [
        ["搜索带里的像素（%d 个系统）" % len(cases), "%d" % band_px],
        ["分数 > 阈值的像素", "%d" % naive["agg"]["above"]],
        ["其中是局部极大的", "%d" % naive["agg"]["raw_peaks"]],
        ["再要求落在\"线/间\"网格 ±0.35 半格内", "%d" % naive["agg"]["grid_kept"]],
        ["再按横向 0.8 格去重，进小节盒子的", "%d" % naive["agg"]["got"]],
        ["其中与真值多重集对上的", "%d" % naive["agg"]["hit"]],
    ]
    report["candidate_space"] = rows
    print(md_table(["级", "候选数"], rows))
    print()

    # ---------------- 6. 分类：自举 medoid 留一法
    print("## 6. 本页自举 medoid + NCC 分类（28 个真图样本，留一法）\n")
    print("弃权条件沿用 legacy：最高分 < 0.70 或对次优类别领先 < 0.05"
          "（`legacy/geometry/staff/templates.py:96-110`）。\n")
    cls_reports = []
    for variant in ("full", "center", "stripped", "oracle"):
        result = classify_experiment(variant)
        cls_reports.append(result)
        print("### 归一化 = `%s`\n" % variant)
        if result["failed"]:
            print("有 %d 个样本没能按几何规则裁出符号框，已跳过：%s\n"
                  % (len(result["failed"]), "、".join(result["failed"])))
        nonzero = [[cls, "; ".join("%s×%d" % (k, v) for k, v in sorted(row.items()) if v)]
                   for cls, row in result["confusion"].items()]
        print(md_table(["真值类", "预测分布（只列非零格）"], nonzero))
        three = result["three"]
        forced = result["three_forced"]
        print("\n- 11 类逐类全中 **%d/%d**，弃权 %d 个，top1−top2 间隔中位数 %.3f；"
              % (result["eleven_exact"], result["n"], result["abstain"],
                 result["margin_median"]))
        print("- 三分类（实心符头 / 空心符头 / 非符头）含弃权 **%d/%d = %s**，"
              "不弃权强制取 top1 **%d/%d = %s**。\n"
              % (three["hit"], three["total"], pct(three["hit"] / three["total"]),
                 forced["hit"], forced["total"], pct(forced["hit"] / forced["total"])))
        rows = [[name, "; ".join("%s×%d" % (k, v) for k, v in sorted(row.items()) if v)]
                for name, row in three["confusion"].items()]
        print(md_table(["真值桶", "预测分布（含弃权）"], rows))
        print()
    report["classification"] = cls_reports
    # oracle 口径的提取可靠性：墨水占比落在两端说明几何规则把框裁错了
    suspicious = []
    for sample in load_head_samples():
        canvas = oracle_canvas(sample)
        if canvas is None:
            suspicious.append((sample["file"], None))
            continue
        frac = float((canvas > 0).mean())
        if frac < 0.10 or frac > 0.95:
            suspicious.append((sample["file"], round(frac, 2)))
    report["oracle_extraction"] = suspicious
    print("`oracle` 口径的提取可靠性：28 个样本里 **%d 个**的框可疑（墨水占比 <0.10 或 >0.95，"
          "说明几何规则把框裁大了或裁进了别的符号）：%s。所以\"用几何规则自动裁出干净符号框\""
          "本身就不稳，分类实验的数字要连同这一点看。\n"
          % (len(suspicious), "、".join("%s(%s)" % (f, v) for f, v in suspicious)))

    # ---------------- 7. 模板来自哪里：本页自举 / 解析几何 / 合成字体
    print("## 7. 模板来自哪里：同一批候选、同一套判定，只换模板来源\n")
    print("判定规则：两个符头模板的最高分 < 0.70 判成非符头；两类分不开（间隔 < 0.05）弃权。"
          "归一化统一用 `oracle`（几何规则裁出符号框；裁错的样本跳过）。\n")
    source_rows = []
    sources = [("medoid", "本页自举 medoid（真图样本，留一法）"),
               ("analytic", "解析几何（椭圆 / 环）")]
    if not args.no_font:
        sources.append(("font", "Bravura 合成字形（实验用）"))
    for source, label in sources:
        result = classify_source(source, "oracle",
                                 geom=(geom["w_deg_median"], geom["h_deg_median"],
                                       geom["angle_median"]))
        if not result:
            continue
        report.setdefault("sources", {})[source] = result
        row = {"source": label, **result}
        source_rows.append(row)
    if source_rows:
        rows = []
        for row in source_rows:
            table = row["table"]
            cells = []
            for bucket in ("filled", "hollow", "other"):
                row_b = table.get(bucket, {})
                cells.append("%d/%d" % (row_b.get(bucket, 0), sum(row_b.values())))
            rows.append([row["source"]] + cells
                        + ["%.3f" % row["filled_score_mean"],
                           "%.3f" % row["hollow_score_mean"],
                           "%.3f" % row["other_score_max"],
                           pct(row["forced_hit"] / max(1, row["total"]))])
        print(md_table(["模板来源", "实心符头", "空心符头", "非符头",
                        "实心样本均分", "空心样本均分", "非符头最高分", "总体"], rows))
        print("\n\"实心/空心样本均分\"是对**同类**模板的分数，和\"非符头最高分\"一起看区分度；"
              "空心符头只有 4 个样本，其中 2 个的几何框裁错了（见上），所以这一列只当参考。\n")
    print("Bravura 来自 `alphaTab` 随包的 `Bravura.otf`（OFL），只在本探针里用；"
          "**产品代码不许依赖外部字体文件**（R-12）。字体合成的好处是\"有全部符号类别、不用样本\"，"
          "代价是多一个几 MB 的资产 + 一条许可证义务 + 字形族和实际刻印对不上。\n")

    # ---------------- 8. 陷阱
    traps = {
        "zero_variance": trap_zero_variance(preps[0]),
        "equal_size": trap_equal_size(preps[0]),
        "one_zero_patch": trap_one_zero_patch(),
    }
    report["traps"] = traps
    print("## 8. 陷阱实测\n")
    z = traps["zero_variance"]
    print("- **常数模板**（全 0 的 13×17）喂 `TM_CCOEFF_NORMED`：**不报错**，%d×%d 的结果图里 "
          "有限格最高分 %s，≥0.99 的格 %d 个（占 %.1f%%）——用"
          "\"有没有异常值\"来判断是发现不了的。"
          % (z["shape"][0], z["shape"][1],
             "%.3f" % z["max_finite"] if z["max_finite"] is not None else "无",
             z["count_ge_099"], 100.0 * z["count_ge_099"] / max(1, z["shape"][0] * z["shape"][1])))
    e = traps["equal_size"]
    print("- **模板与候选同尺寸**：%.0f×%.0f 的模板在 %d 宽的搜索带上出 %d×%d 的分数图；"
          "而在和模板一样大的 patch 上只出 %d×%d——退化成\"给一个位置打分\"，"
          "没有局部极大可找，于是不能做检测，只能做分类。"
          % (e["template_shape"][0], e["template_shape"][1], preps[0]["ink"].shape[1],
             e["band_result_shape"][0], e["band_result_shape"][1],
             e["equal_size_result_shape"][0], e["equal_size_result_shape"][1]))
    oz = traps["one_zero_patch"]
    if oz:
        print("- **0/1 patch 陷阱**（旧项目 `reader/glyphs.py:24-41` 的写法）：把两张 0/1 掩膜再走一次 "
              "`arr < 128`，墨迹占比从 %.3f 变成 %.3f（全黑），于是**两个完全不同的符号**"
              "（实心符头 vs 四分休止）的 NCC 从 %.3f 变成 %.3f——不报错，分数还\"更漂亮\"。"
              % (oz["ink_frac_correct"], oz["ink_frac_broken"],
                 oz["correct_ncc"], oz["broken_ncc"]))
    print()

    OUT_JSON.parent.mkdir(parents=True, exist_ok=True)
    # 全量跑写到固定路径（文档引用的就是这份）；--quick / --no-font 另存，别覆盖它
    tail = "".join(s for s, on in (("_quick", args.quick), ("_nofont", args.no_font)) if on)
    target = OUT_JSON.with_name(OUT_JSON.stem + tail + OUT_JSON.suffix)
    target.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
    print("原始数字已写入 `%s`。" % target.relative_to(REPO).as_posix())


if __name__ == "__main__":
    main()
