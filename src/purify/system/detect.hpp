#pragma once

// purify/system：乐谱行（系统）检测。
// P1 阶段从 stitch/system_seam.cpp 原样抽出，把散落的常量集中到 SystemDetectParams；
// 默认参数与抽取前逐位相同，所以 V 拼接行为不变。
// P2 增加按声明严格配对的布局识别（layout.cpp）。净化后的拼接页页高 3000–4000 px，
// 页高比例阈值会把 staff/TAB 与相邻系统并块，布局路径改用“线距倍数 + 结构配对”。

#include <span>
#include <vector>

#include "../internal/image_ops.hpp"
#include "../internal/system_band.hpp"

namespace aiaomr::purify::detail {

struct SystemDetectParams {
    double line_pixel_fraction{
        0.60}; // 行暗像素占宽度的比例下限 → 视为线行（梁/符头行 <0.6，避免并进线簇）
    int line_cluster_gap{3};             // 同一根线内部允许的行距
    double block_gap_fraction{0.04};     // 行内块的行距上限（占帧高）
    double pair_gap_fraction{0.12};      // 五线块与 TAB 块的配对间隙上限（占帧高）
    double top_margin_fraction{0.025};   // 带上方白边（占帧高）
    double bottom_margin_fraction{0.02}; // 带下方白边（占帧高）
    int min_band_height{20};             // 低于该高度的带丢弃（px）
    int low_band_min_count{3};           // 带数达到该值才做“半系统”过滤
    double low_band_height_ratio{0.45};  // 半系统阈值 = 带高中位数 × 该比例（下限 50 px）
    // V 拼接页上的短带可能是被帧边切掉的真系统，按 clipped_* 保留而不是当半系统丢掉。
    bool drop_half_bands{true};          // 默认 true = 抽取前行为
    // ---- 按线距自适应的布局检测（detect_system_bands_by_spacing；V 拼接不用）----
    // 以估出的 staff 线距 s 为基准：净化页经拼接/缩放后线距只有 13–17 px，而页高比例
    // 阈值会大到把 staff/TAB（间隔 4.3–8.6s）和相邻系统（3.5–15s）并块或错配。
    double block_gap_line_spacings{2.2};    // 块内 gap = 2.2s：> TAB 弦距 1.5s，< staff→TAB
    double block_kind_tolerance{0.25};      // 块内中位间距距 1.0s / 1.5s 的容差（判定 staff/tab）
    double tab_spacing_ratio{1.5};          // TAB 弦距 ≈ 1.5×staff 线距（实测 1.47–1.57）
    double tab_merge_line_spacings{3.4};    // 缺一根弦时相邻 tab 块间距 3s，仍合并成一块
    double max_band_line_spacings{20.0};    // staff→TAB 成同一系统的最大间距（帧缩放会漂移）
    // 无 TAB 页的纯 staff 声明行数（每 system 的 staff 行数）；0=未声明。只在页内没有任何 TAB
    // 块时生效：staff 块数能整除它则每 K 块成一条系统，否则退回相邻块间距分组。
    int declared_staff_rows{0};
    // 行模式（row mode）在纯 staff 页：staff 块数不能被 declared_staff_rows 整除时，仍按
    // 声明行数成组（余块单独成带，留给 partial/覆盖逻辑），而不是退回“间距分组”把整帧并成
    // 一条带。布局路径保持 false（不整除时不猜）。
    bool group_staff_rows_partial{false};
    double spacing_cluster_upper_ratio{1.35};  // 估 s 时 [base, ratio×base] 内的 gap 参与中位数
    int min_spacing_gap_count{3};           // 估 s 的直方图最小计数（staff 块 4 gap、TAB 块 3 gap）
    int staff_evidence_min_lines{5};        // 页内有 ≥5 线的 staff 候选才相信 1.0s 块是 staff
    int min_first_block_lines{3};           // 首块线数下限：页边 1–2 行残线不单独成系统
    // 残区短带（最后一条带以下）局部线距估计失败时，是否复用全页线距重试：布局路径打开
    // （页底短系统会因单系统 gap 计数不足被误分成 staff-only）；V 拼接保持 false，不改已
    // 冻结的末行短带行为。
    bool retry_short_bottom_band_with_page_spacing{false};
    // 残区短带是否必须含 TAB 块：有 TAB 的页面/推断布局沿用 true（缺 TAB 的残区可能是页脚
    // 残线）；声明行只有 staff 的纯 staff 页为 false，页底短系统本来就只有一个 5 线组。
    bool bottom_band_requires_tab{true};
    // 布局路径的自适应灰度阈值（净化页线可能被缩放到 ~170–200，固定 170 会漏线）：
    // cut = clamp(p80 − offset, min, max)，与 skeleton 的 adaptive_cut 同口径。
    double layout_ink_percentile{0.80};
    double layout_ink_cut_offset{60.0};
    double layout_ink_cut_min{60.0};
    double layout_ink_cut_max{200.0};
};

// 一帧灰度图的系统带（页面坐标）。不足 2 个可用带时返回空。
// 用页高比例阈值；保持抽取前的逐位行为，V 拼接依赖它。
std::vector<SystemBand> detect_system_bands(const GrayImage& gray,
                                            const SystemDetectParams& params = {});

// 布局用的自适应检测：自适应灰度阈值取线行，按线距 2.2s 分组线块，再用“块内线距 ≈1.0s
// 还是 ≈1.5s”判 staff/TAB 型；缺弦切开的同型块先合并，再按结构（staff → 紧随的 TAB）组带。
// 拼接页上 staff→TAB 间距随帧缩放漂移，固定 gap 窗口不可靠；TAB-only 页整页按 TAB 成带。
std::vector<SystemBand> detect_system_bands_by_spacing(const GrayImage& gray,
                                                       const SystemDetectParams& params = {});

}  // namespace aiaomr::purify::detail
