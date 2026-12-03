#include "detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "detect/internal.hpp"

namespace aiaomr::purify::detail {

namespace {

std::vector<SystemBand> bands_from_centers(const GrayImage& gray, const std::vector<int>& centers,
                                           const SystemDetectParams& params) {
    if (centers.empty()) {
        return {};
    }
    const int spacing = estimate_line_spacing(centers, params);
    if (spacing <= 0) {
        return {};
    }
    const std::vector<TypedBlock> blocks = build_typed_blocks(centers, spacing, params);
    if (blocks.empty()) {
        return {};
    }
    // 带的上下边只用于诊断与 where 标注；layout 会按 deg 公式重算 band/core。
    const BandMargins margins = proportional_margins(gray.height, params, spacing);
    const double max_band_gap = params.max_band_line_spacings * spacing;
    std::vector<SystemBand> bands;
    for (std::size_t index = 0; index < blocks.size();) {
        const TypedBlock& block = blocks[index];
        if (block.kind == BlockKind::kStaff) {
            // 一个 staff 型块 + 紧随其后的 tab 型块 = 一条系统；下一块若是 staff 型则另起系统。
            const TypedBlock* tab = nullptr;
            const std::size_t next = index + 1;
            if (next < blocks.size() && blocks[next].kind == BlockKind::kTab &&
                static_cast<double>(blocks[next].begin() - block.end()) <= max_band_gap) {
                tab = &blocks[next];
            }
            if (block.lines() >= params.min_first_block_lines) {
                if (auto band = make_typed_band(gray, &block, tab, margins, params, spacing)) {
                    bands.push_back(std::move(*band));
                }
            }
            index = tab != nullptr ? next + 1 : index + 1;
            continue;
        }
        if (block.kind == BlockKind::kTab) {
            // 没有 staff 的 tab 块独立成带：TAB-only 页要能产出 rows=[kTab]。
            if (block.lines() >= params.min_first_block_lines) {
                if (auto band = make_typed_band(gray, nullptr, &block, margins, params, spacing)) {
                    bands.push_back(std::move(*band));
                }
            }
            ++index;
            continue;
        }
        // 判不出型的块（页边残线等）丢弃。
        ++index;
    }
    drop_half_bands(bands, params);
    return bands;
}

GrayImage copy_rows(const GrayImage& gray, int y0) {
    GrayImage crop;
    crop.width = gray.width;
    crop.height = gray.height - y0;
    crop.pixels.resize(static_cast<std::size_t>(crop.width) *
                       static_cast<std::size_t>(crop.height));
    for (int y = 0; y < crop.height; ++y) {
        const auto begin = gray.pixels.begin() + static_cast<std::ptrdiff_t>(gray.index(0, y0 + y));
        std::copy_n(begin, gray.width,
                    crop.pixels.begin() + static_cast<std::ptrdiff_t>(crop.index(0, y)));
    }
    return crop;
}

// 视频末行只有半页宽（hanabi 105-107）：固定 0.6 的线行比例会把整行丢掉，后续拼接/裁剪也
// 就看不到它。全页检测之后，在最后一条带的下方残区用“本区最长线行”的相对阈值再找一次；
// 残区里的横梁行比谱线短，仍被相对阈值排除。只接受 staff+TAB 结构，避免页脚横线成带。
void append_short_bottom_band(const GrayImage& gray, double dark_cut,
                              const SystemDetectParams& params, std::vector<SystemBand>* bands) {
    constexpr double kMinRowFraction = 0.25;
    constexpr double kRelativeRowFraction = 0.75;
    constexpr int kMinResidualRows = 40;
    constexpr int kMinStaffLines = 3;
    constexpr int kMinTabLines = 3;
    if (bands->empty()) {
        return;
    }
    const int crop_top = bands->back().y1;
    if (gray.height - crop_top < kMinResidualRows) {
        return;
    }
    const GrayImage crop = copy_rows(gray, crop_top);
    const std::vector<int> centers = detect_line_centers_relative(
        crop, dark_cut, kMinRowFraction, kRelativeRowFraction, params.line_cluster_gap);
    if (centers.empty()) {
        return;
    }
    SystemDetectParams relaxed = params;
    relaxed.drop_half_bands = false;
    std::vector<SystemBand> extra = bands_from_centers(crop, centers, relaxed);
    for (SystemBand& band : extra) {
        if (band.staff_lines < kMinStaffLines || band.tab_lines < kMinTabLines) {
            continue;
        }
        band.y0 += crop_top;
        band.y1 += crop_top;
        band.first_line += crop_top;
        for (int& center : band.first_line_centers) {
            center += crop_top;
        }
        for (int& center : band.second_line_centers) {
            center += crop_top;
        }
        bands->push_back(std::move(band));
    }
}

} // namespace

std::vector<SystemBand> detect_system_bands(const GrayImage& gray,
                                            const SystemDetectParams& params) {
    const std::vector<int> centers = detect_line_centers(gray, params, kDarkThreshold);
    if (centers.empty()) {
        return {};
    }
    const int spacing = estimate_line_spacing(centers, params);
    const BandGaps gaps = proportional_gaps(gray.height, params, spacing);
    const std::vector<Block> blocks = group_line_blocks(centers, gaps.block);
    if (blocks.empty()) {
        return {};
    }
    std::vector<SystemBand> bands =
        build_bands_by_gap(gray, centers, blocks, gaps.pair,
                           proportional_margins(gray.height, params, spacing), params);
    drop_half_bands(bands, params);
    return bands;
}

std::vector<SystemBand> detect_system_bands_by_spacing(const GrayImage& gray,
                                                       const SystemDetectParams& params) {
    const double dark_cut = adaptive_layout_cut(gray, params);
    const std::vector<int> centers = detect_line_centers(gray, params, dark_cut);
    std::vector<SystemBand> bands = bands_from_centers(gray, centers, params);
    append_short_bottom_band(gray, dark_cut, params, &bands);
    return bands;
}

} // namespace aiaomr::purify::detail
