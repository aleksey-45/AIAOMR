#include "detect.hpp"

#include <cstddef>
#include <utility>
#include <vector>

#include "detect/internal.hpp"

namespace aiaomr::purify::detail {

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
    std::vector<SystemBand> bands = build_bands_by_gap(
        gray, centers, blocks, gaps.pair, proportional_margins(gray.height, params, spacing),
        params);
    drop_half_bands(bands, params);
    return bands;
}

std::vector<SystemBand> detect_system_bands_by_spacing(const GrayImage& gray,
                                                       const SystemDetectParams& params) {
    const std::vector<int> centers =
        detect_line_centers(gray, params, adaptive_layout_cut(gray, params));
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

} // namespace aiaomr::purify::detail
