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
                                           const SystemDetectParams& params,
                                           int spacing_override = 0) {
    if (centers.empty()) {
        return {};
    }
    const int spacing =
        spacing_override > 0 ? spacing_override : estimate_line_spacing(centers, params);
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
    const auto usable_staff = [&params](const TypedBlock& block) {
        return block.kind == BlockKind::kStaff && block.lines() >= params.min_first_block_lines &&
               block.lines() <= kMaxSingleStaffBlockLines;
    };
    const auto oversized_staff = [](const TypedBlock& block) {
        return block.kind == BlockKind::kStaff && block.lines() > kMaxSingleStaffBlockLines;
    };
    const auto within_band_gap = [max_band_gap](const TypedBlock& upper, const TypedBlock& lower) {
        return static_cast<double>(lower.begin() - upper.end()) <= max_band_gap;
    };
    const auto close_band = [&](std::span<const TypedBlock*> staffs, const TypedBlock* tab) {
        if (auto band = make_typed_band(gray, staffs, tab, margins, params, spacing)) {
            bands.push_back(std::move(*band));
        }
    };
    const bool page_has_tab =
        std::any_of(blocks.begin(), blocks.end(),
                    [](const TypedBlock& block) { return block.kind == BlockKind::kTab; });
    if (page_has_tab) {
        // 有 TAB 锚点：连续 staff 块 + 其后的 TAB = 一条系统（旧 1 staff + TAB 是一条的特例）。
        for (std::size_t index = 0; index < blocks.size();) {
            const TypedBlock& block = blocks[index];
            if (block.kind == BlockKind::kTab) {
                // 没有 staff 的 tab 块独立成带：TAB-only 页/残 tab 才能产出 rows=[kTab]。
                if (block.lines() >= params.min_first_block_lines) {
                    close_band(std::span<const TypedBlock*>{}, &block);
                }
                ++index;
                continue;
            }
            if (block.kind != BlockKind::kStaff) {
                ++index; // 判不出型的块（页边残线等）丢弃。
                continue;
            }
            if (oversized_staff(block)) {
                // 粘连块沿用旧两槽行为：只与紧随其后的 TAB 配对，不并入邻系统。
                const TypedBlock* tab = nullptr;
                std::size_t cursor = index + 1;
                if (cursor < blocks.size() && blocks[cursor].kind == BlockKind::kTab &&
                    within_band_gap(block, blocks[cursor])) {
                    tab = &blocks[cursor];
                    ++cursor;
                }
                const TypedBlock* only = &block;
                close_band(std::span<const TypedBlock*>(&only, 1), tab);
                index = cursor;
                continue;
            }
            if (!usable_staff(block)) {
                ++index; // 过短的 staff 残块不并入邻系统。
                continue;
            }
            std::vector<const TypedBlock*> staffs{&block};
            std::size_t cursor = index + 1;
            while (cursor < blocks.size() && usable_staff(blocks[cursor]) &&
                   within_band_gap(*staffs.back(), blocks[cursor])) {
                staffs.push_back(&blocks[cursor]);
                ++cursor;
            }
            const TypedBlock* tab = nullptr;
            if (cursor < blocks.size() && blocks[cursor].kind == BlockKind::kTab &&
                within_band_gap(*staffs.back(), blocks[cursor])) {
                tab = &blocks[cursor];
                ++cursor;
            }
            close_band(staffs, tab);
            index = cursor;
        }
    } else {
        // 无 TAB 页没有锚点：纯 staff 声明能整除页内可用 staff 块数时每 K 块一条系统（例如
        // 2×11）；不整除时不猜，退回间距分组，由 layout 的 undeclared/mismatch 与歧义 warning
        // 暴露。粘连/残块按旧行为单独成带或丢弃，不参与 K 计数。
        std::size_t usable_count = 0;
        for (const TypedBlock& block : blocks) {
            if (usable_staff(block)) {
                ++usable_count;
            }
        }
        std::size_t per_system = 0;
        if (params.declared_staff_rows > 0 &&
            usable_count >= static_cast<std::size_t>(params.declared_staff_rows) &&
            (usable_count % static_cast<std::size_t>(params.declared_staff_rows) == 0 ||
             params.group_staff_rows_partial)) {
            per_system = static_cast<std::size_t>(params.declared_staff_rows);
        }
        std::vector<const TypedBlock*> pending;
        const auto flush = [&]() {
            if (pending.empty()) {
                return;
            }
            close_band(std::span<const TypedBlock*>(pending), nullptr);
            pending.clear();
        };
        for (std::size_t index = 0; index < blocks.size();) {
            const TypedBlock& block = blocks[index];
            if (block.kind != BlockKind::kStaff) {
                ++index;
                continue;
            }
            if (oversized_staff(block)) {
                flush();
                const TypedBlock* only = &block;
                close_band(std::span<const TypedBlock*>(&only, 1), nullptr);
                ++index;
                continue;
            }
            if (!usable_staff(block)) {
                ++index;
                continue;
            }
            pending.push_back(&block);
            ++index;
            bool close_pending = false;
            if (per_system > 0) {
                close_pending = pending.size() == per_system;
            } else {
                const TypedBlock* next_staff = nullptr;
                for (std::size_t peek = index; peek < blocks.size(); ++peek) {
                    if (blocks[peek].kind == BlockKind::kStaff) {
                        next_staff = &blocks[peek];
                        break;
                    }
                }
                close_pending = next_staff == nullptr || !usable_staff(*next_staff) ||
                                !within_band_gap(*pending.back(), *next_staff);
            }
            if (close_pending) {
                flush();
            }
        }
        flush();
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
                              const SystemDetectParams& params, int page_spacing,
                              std::vector<SystemBand>* bands) {
    constexpr double kMinRowFraction = 0.25;
    constexpr double kRelativeRowFraction = 0.75;
    constexpr int kMinResidualRows = 40;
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
    const auto usable_band = [&params](const SystemBand& band) {
        if (band.staff_lines < kMinStaffLines) {
            return false;
        }
        return !params.bottom_band_requires_tab || band.tab_lines >= kMinTabLines;
    };
    const auto has_usable_band = [&usable_band](const std::vector<SystemBand>& found) {
        return std::any_of(found.begin(), found.end(), usable_band);
    };
    if (!has_usable_band(extra) && page_spacing > 0 &&
        params.retry_short_bottom_band_with_page_spacing) {
        // 残区常只有一条短系统：线距直方图每个值只出现 1–2 次（< min_spacing_gap_count），
        // 局部估计会退化为“staff→TAB 间距 + 弦距”的混合中位数，把 TAB 块误判成 staff，
        // 整条短带因缺 TAB 被丢。布局路径复用全页线距重试；已识别出带的残区保持不变。
        extra = bands_from_centers(crop, centers, relaxed, page_spacing);
    }
    for (SystemBand& band : extra) {
        if (!usable_band(band)) {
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
        for (SystemBandBlock& block : band.blocks) {
            for (int& center : block.centers) {
                center += crop_top;
            }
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
    // 全页线距同时供主检测与残区短带复用：残区单系统的 gap 直方图计数不足时不能自估。
    const int page_spacing = estimate_line_spacing(centers, params);
    std::vector<SystemBand> bands = bands_from_centers(gray, centers, params, page_spacing);
    append_short_bottom_band(gray, dark_cut, params, page_spacing, &bands);
    return bands;
}

} // namespace aiaomr::purify::detail
