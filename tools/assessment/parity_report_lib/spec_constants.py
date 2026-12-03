"""parity_report 的只读常量：unit 分组、生产阈值、ImagingParams、parity 断言。"""

from __future__ import annotations

from typing import Any

# fixed dump 里的 unit -> parity 分组
DEFAULT_UNITS: dict[str, str] = {
    "kletka": "P_scan",
    "hanabi": "V_video",
    "da_shi_sui_xiong_kou": "V_row",
}

# 当前生产代码里的绝对阈值（只读引用，用于反算通过率；文件:行号写在 narrative 里）。
# 每一项：(id, 指标, 比较符, 阈值, 说明)
CODE_THRESHOLDS: list[dict[str, Any]] = [
    {
        "id": "multi_rest_p_bar_thickness",
        "metric": "line_thickness_deg",
        "op": "<=",
        "value": 0.20,
        "source": "src/skeleton/system/printed/count.cpp:228（P 口径 count_bar_min_thickness_deg=0.20）",
        "why": "多小节粗条按“明显厚于谱线光栅”判；P 阈值 0.20deg。若 V 的谱线光栅本身接近/超过该值，含义不一致。",
    },
    {
        "id": "multi_rest_v_bar_thickness",
        "metric": "line_thickness_deg",
        "op": "<=",
        "value": 0.35,
        "source": "src/skeleton/system/printed/count.cpp:227（V 口径 video_bar_min_thickness_deg=0.35）",
        "why": "V 专用粗条厚度门。",
    },
    {
        "id": "tab_line_filter_coverage",
        "metric": "tab_line_coverage",
        "op": ">=",
        "value": 0.85,
        "source": "src/skeleton/system/lines/tab.cpp:107-117（line_runs 对厚线组只留 coverage>=0.85）",
        "why": "TAB 线过滤按绝对覆盖率；视频叠色/页缝会让真 TAB 线降到 0.66–0.81。",
    },
    {
        "id": "tab_line_recovery_coverage",
        "metric": "tab_line_coverage",
        "op": ">=",
        "value": 0.55,
        "source": "src/skeleton/system/lines/tab.cpp:119（kRecoveryMinCoverage=0.55）",
        "why": "TAB 线恢复门；为 da_shi 行模式页加的绝对阈值。",
    },
    {
        "id": "notehead_template_height_band",
        "metric": "notehead_height_deg",
        "op": "in",
        "value": [0.50, 1.20],
        "source": "src/measure/staff/head/head_templates.cpp:247-262（椭圆模板 a/e 族生成的宽高）",
        "why": "符头模板族按 deg 生成；用固定带检查 P/V 是否同一字形尺度。",
    },
    {
        "id": "printed_digit_p_search_band",
        "metric": "printed_digit_height_deg",
        "op": "in",
        "value": [0.35, 2.60],
        "source": "configs/skeleton.toml:128-129（printed_glyph_search_min/max_height_deg，P 口径）",
        "why": "P 印刷号搜索字号带。",
    },
    {
        "id": "printed_digit_v_glyph_band",
        "metric": "printed_digit_height_deg",
        "op": "in",
        "value": [0.80, 1.70],
        "source": "configs/skeleton.toml:169-170（video_printed_glyph_min/max_height_deg）",
        "why": "V 专用字号带；P 数字若用 V 带会被预滤掉（见 printed/number.cpp:128-132）。",
    },
    {
        "id": "stem_width_px",
        "metric": "stem_width_px",
        "op": "<=",
        "value": 2.0,
        "source": "src/measure/staff/beam/adaptive.cpp:111-114（stem_width=max(2.0, ...) px）",
        "why": "梁厚 ratio 闸用符干宽 px 当基准；视频量化到 1px 时 2px 下限改变语义。",
    },
    {
        "id": "ui_ratio_sanity",
        "metric": "ui_ratio",
        "op": "<=",
        "value": 0.02,
        "source": "src/measure/audit/audit.cpp:35-76（UI mask 只读观测；阈值经验值）",
        "why": "UI 叠色覆盖率；P 扫描不应有 UI，V 允许少量播放头/高亮。",
    },
]

# 最小 ImagingParams：字段 -> 取值来源（每组 p50 会写进报告）。
IMAGING_PARAMS: list[dict[str, Any]] = [
    {"name": "deg", "unit": "px", "source": "skeleton.systems[].deg", "update": "每系统"},
    {"name": "staff_spacing_px", "unit": "px", "source": "staff 行中位间距", "update": "每系统"},
    {"name": "tab_spacing_px", "unit": "px", "source": "tab 行中位间距", "update": "每系统"},
    {
        "name": "line_thickness_deg",
        "unit": "deg",
        "source": "staff.png 厚线簇中位厚度 / deg",
        "update": "每页",
    },
    {
        "name": "stroke_thickness_deg",
        "unit": "deg",
        "source": "stem 框宽 px / deg（无 stem 时用 line_thickness*1.5 兜底）",
        "update": "每页",
    },
    {
        "name": "blur_proxy",
        "unit": "ratio",
        "source": "staff.png 线行中间灰度像素占比（越大越糊）",
        "update": "每页",
    },
    {
        "name": "contrast",
        "unit": "ratio",
        "source": "裁片 paper_p90-ink_p10 / 255",
        "update": "每页",
    },
    {
        "name": "ui_ratio",
        "unit": "ratio",
        "source": "audit.metrics.mask_coverage.ui",
        "update": "每格（页面 mask 可用时改为每页）",
    },
    {
        "name": "symbol_mask_ratio",
        "unit": "ratio",
        "source": "audit.metrics.mask_coverage.symbol",
        "update": "每格",
    },
]

# parity 断言：P_scan vs V_video / V_row 的无量纲中位比容差。
# kind: abs_from_one=左组中位与 1 的绝对差；absdiff=两组中位绝对差；ratio=比值 [0.9,1.1]；
#       ratio_wide=比值 [0.75,1.25]（印刷号代理量噪声更大）。
PARITY_ASSERTIONS: list[dict[str, Any]] = [
    {
        "id": "staff_spacing_over_deg",
        "metric": "staff_spacing_px_over_deg",
        "kind": "abs_from_one",
        "tolerance": 0.05,
        "target": "|median-1| <= 0.05",
        "why": "deg 本身应由 staff spacing 定义；两者不一致说明 deg 估计偏了。",
    },
    {
        "id": "tab_spacing_over_deg",
        "metric": "tab_spacing_over_deg",
        "kind": "ratio",
        "target": "P/V 中位比 ∈ [0.90, 1.10]",
        "why": "P/V 是同一排版字体，TAB 弦距/五线距应一致。",
    },
    {
        "id": "line_thickness_over_deg",
        "metric": "line_thickness_deg",
        "kind": "absdiff",
        "tolerance": 0.10,
        "target": "P/V 绝对差 <= 0.10deg",
        "why": "成像域参数；粗条/线过滤阈值应按它归一化。",
    },
    {
        "id": "notehead_height_over_deg",
        "metric": "notehead_height_deg",
        "kind": "ratio",
        "target": "P/V 中位比 ∈ [0.90, 1.10]",
        "why": "同一字形；若偏离说明模板/检测的尺度带需要按 deg 归一化。",
    },
    {
        "id": "printed_digit_height_over_deg",
        "metric": "printed_digit_height_deg",
        "kind": "ratio_wide",
        "target": "P/V 中位比 ∈ [0.75, 1.25]",
        "why": "印刷号字体应同尺度；V 的模糊会把字高轻微拉宽。",
    },
]
