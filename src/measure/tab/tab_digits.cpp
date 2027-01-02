#include "tab_digits.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "tab_digits_internal.hpp"

// M3-TAB：TAB 数字块扫描。参考旧 v0 archive/.../locate/tab/{digit_scan,digit_read,slides}.py，
// 判据按新页实测复核（P 页 TAB 弦距实测 30/35/53 px，V/hanabi 视频帧实测 26 px）。要点：
//   - 坐标/单位归一化：输入是裁片像素坐标；所有长度阈值以 TAB 弦距为单位（见 api.hpp 文件头），
//     不写死 P 页 px；输出证据框是裁片像素，列 x_ratio 由 api 层按 中心/裁片宽 换算；
//   - 不抹弦线：这些谱的弦线在数字处断开，数字是独立连通域，只按形状剔除线/小节线/谱号碎块；
//   - 尺寸/面积/弦线距离阈值都以 TAB 弦距为单位，从 MeasureThresholds 读取；
//   - 滑弦斜线按"同弦中位高 × 0.82、宽 ≥ 高 × 0.90"剔除（config 的 slide_* 比值）；
//   - 同弦相邻字形（间隙 ≤ glyph_gap_deg）合并成块，最多 2 个；括号 `(3)` 剥离并标 tied；
//   - 块中心离最近弦线 > string_center_max_deg 或分类不可读 → 块带原因码，不猜。
// 本文件含弦带准备（tab_spacing/build_tab_band）与编排：连通域在 digits/components，
// 候选/分块在 digits/candidates，读字形与原因码在 digits/blocks。

namespace aiaomr::measure::detail {

// TAB 数字块的弦带准备：弦距估计 + 裁片自身二值化 + 连通域。
// 不抹弦线：这些谱的弦线在数字处断开，数字是独立连通域（见本文件头）。

double tab_spacing(const std::vector<float>& tab_lines) {
    // 弦距：TAB 相邻弦线的中位间距（px）。P 页 TAB 弦距约 1.4–1.5 倍五线谱 deg。
    // 少于 2 条线没有间距可估：直接返回 0，避免空 vector 下标或 size-1 下溢。
    if (tab_lines.size() < 2) {
        return 0.0;
    }
    std::vector<double> spacings;
    spacings.reserve(tab_lines.size() - 1);
    for (std::size_t index = 1; index < tab_lines.size(); ++index) {
        spacings.push_back(static_cast<double>(tab_lines[index]) -
                           static_cast<double>(tab_lines[index - 1]));
    }
    std::sort(spacings.begin(), spacings.end());
    const double spacing = spacings[spacings.size() / 2];
    return spacing <= 1.0 ? 0.0 : spacing;
}

namespace {

const char* build_tab_band(const common::Image& image, const std::vector<float>& tab_lines,
                           double band_pad, TabBand& band) {
    const int width = image.width;
    const int height = image.height;
    const int band_top = std::max(
        0, static_cast<int>(std::lround(static_cast<double>(tab_lines.front()) - band_pad)));
    const int band_bottom = std::min(
        height,
        static_cast<int>(std::lround(static_cast<double>(tab_lines.back()) + band_pad)) + 1);
    if (band_bottom - band_top < 3) {
        return kReasonBandTooSmall;
    }

    // 裁片自身二值化：阈值取 (min+max)/2（裁片一定同时有纸色和墨色，中点切分自足）。
    int minimum = 255;
    int maximum = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int value = gray_of(image, x, y);
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
        }
    }
    if (maximum - minimum < kMinGraySpan) {
        return kReasonBlankCrop;
    }
    const int cut = (minimum + maximum) / 2;
    band.top = band_top;
    band.height = band_bottom - band_top;
    band.ink.assign(static_cast<std::size_t>(width) * band.height, 0);
    for (int y = 0; y < band.height; ++y) {
        for (int x = 0; x < width; ++x) {
            band.ink[static_cast<std::size_t>(y) * width + x] =
                gray_of(image, x, band_top + y) < cut ? 1 : 0;
        }
    }
    band.map = components_of(band.ink, width, band.height);
    return nullptr;
}

} // namespace

const char* prepare_tab_candidates(const common::Image& image, const std::vector<float>& tab_lines,
                                   const ReadOptions& options, TabBand& band, double& spacing,
                                   std::vector<Candidate>& candidates) {
    if (image.empty() || tab_lines.size() < 2) {
        return tab_lines.size() < 2 ? kReasonMissingLines : kReasonBandTooSmall;
    }
    spacing = tab_spacing(tab_lines);
    if (spacing <= 0.0) {
        return kReasonSpacingInvalid;
    }
    const MeasureThresholds::TabDigits& digits = options.thresholds.tab_digits;
    const char* band_reason = build_tab_band(image, tab_lines, digits.band_pad_deg * spacing, band);
    if (band_reason != nullptr) {
        return band_reason;
    }
    candidates = build_tab_candidates(band, tab_lines, spacing, options.thresholds);
    filter_slide_candidates(candidates, tab_lines, digits);
    return nullptr;
}

TabScan scan_tab_digits(const common::Image& image, const std::vector<float>& tab_lines,
                        const MeasureContext& context, const ReadOptions& options) {
    TabScan scan;
    double spacing = 0.0;
    TabBand band;
    std::vector<Candidate> candidates;
    if (const char* reason =
            prepare_tab_candidates(image, tab_lines, options, band, spacing, candidates);
        reason != nullptr) {
        scan.reason = reason;
        return scan;
    }
    scan.spacing = spacing;
    const MeasureThresholds::TabDigits& digits = options.thresholds.tab_digits;
    std::vector<std::vector<Candidate*>> groups = group_tab_candidates(candidates, spacing, digits);
    build_tab_blocks(image, groups, context, options, scan.blocks);
    sort_tab_blocks(scan.blocks);
    // 滑线检测复用同一张 band ink（原先 detect_tab_slides 会重算整图 min/max + band ink）。
    scan.band_ink = std::move(band.ink);
    scan.band_top = band.top;
    scan.band_height = band.height;
    return scan;
}

} // namespace aiaomr::measure::detail
