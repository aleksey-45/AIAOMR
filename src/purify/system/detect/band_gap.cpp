#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../internal/system_band.hpp"
#include "../detect.hpp"

namespace aiaomr::purify::detail {

// V 拼接路径的线块：按 gap 聚中心，块内 < 2 行的残线丢弃。
std::vector<Block> group_line_blocks(std::span<const int> centers, int block_gap) {
    if (centers.empty()) {
        return {};
    }
    std::vector<Block> blocks;
    Block current{centers.front(), centers.front(), 1, 0};
    for (std::size_t index = 1; index < centers.size(); ++index) {
        const int y = centers[index];
        if (y - current.end <= block_gap) {
            current.end = y;
            ++current.lines;
        } else {
            blocks.push_back(current);
            current = Block{y, y, 1, index};
        }
    }
    blocks.push_back(current);
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(),
                                [](const Block& block) { return block.lines < 2; }),
                 blocks.end());
    return blocks;
}

void accumulate_band_ink(SystemBand& band, const GrayImage& gray) {
    // 统计带上下白边里的墨迹：同一系统在两帧里可能一个完整、一个被截断，
    // 完整版本的墨迹更多，拼接时优先选完整版本（完整覆盖截断）。
    const int height = band.y1 - band.y0;
    const int top_strip = std::max(8, height / 4);
    const int bottom_strip = std::max(8, height / 8);
    // 整数像素 (double)v < kDarkThreshold 等价于 v < ceil(kDarkThreshold)；按行指针
    // 顺序扫描，省掉每像素 GrayImage::at 的 y*width 下标重算。
    const int dark_cut = static_cast<int>(std::ceil(kDarkThreshold));
    for (int y = band.y0; y < std::min(band.y1, band.y0 + top_strip); ++y) {
        const uint8_t* row = gray.pixels.data() + gray.index(0, y);
        for (int x = 0; x < gray.width; ++x) {
            band.top_ink += row[x] < dark_cut ? 1 : 0;
        }
    }
    for (int y = std::max(band.y0, band.y1 - bottom_strip); y < band.y1; ++y) {
        const uint8_t* row = gray.pixels.data() + gray.index(0, y);
        for (int x = 0; x < gray.width; ++x) {
            band.bottom_ink += row[x] < dark_cut ? 1 : 0;
        }
    }
}

// V 拼接路径的带：第一块 + 可选第二块，历史字段语义（staff_lines/tab_lines）。
// 第一块必定来自“首个未消费线块”；second 为空表示这条带只有一个线块。
std::optional<SystemBand> make_band(const GrayImage& gray, std::span<const int> centers,
                                    const Block& first, const Block* second,
                                    const BandMargins& margins, const SystemDetectParams& params) {
    SystemBand band;
    band.y0 = std::max(0, first.begin - margins.top);
    band.y1 = std::min(gray.height, (second != nullptr ? second->end : first.end) + margins.bottom);
    band.first_line = first.begin;
    band.staff_lines = first.lines;
    band.tab_lines = second != nullptr ? second->lines : 0;
    // 线块的行中心随带一起返回：布局按声明配对时直接复用，不再扫一遍整页。
    band.first_line_centers.assign(
        centers.begin() + static_cast<std::ptrdiff_t>(first.first_center),
        centers.begin() + static_cast<std::ptrdiff_t>(first.first_center + first.lines));
    if (second != nullptr) {
        band.second_line_centers.assign(
            centers.begin() + static_cast<std::ptrdiff_t>(second->first_center),
            centers.begin() + static_cast<std::ptrdiff_t>(second->first_center + second->lines));
    }
    // 旧两槽语义不变：首块按 staff、第二块按 TAB 记块类型证据；V 路径不识别多 staff。
    band.blocks.push_back(SystemBandBlock{common::RowKind::kStaff, band.first_line_centers});
    if (second != nullptr) {
        band.blocks.push_back(SystemBandBlock{common::RowKind::kTab, band.second_line_centers});
    }
    if (band.y1 - band.y0 < params.min_band_height) {
        return std::nullopt;
    }
    accumulate_band_ink(band, gray);
    return band;
}

// V 拼接路径：系统 = 五线块 + TAB 块（两块相邻、间隙在页高比例阈值内）。
std::vector<SystemBand> build_bands_by_gap(const GrayImage& gray, std::span<const int> centers,
                                           std::span<const Block> blocks, int pair_gap,
                                           const BandMargins& margins,
                                           const SystemDetectParams& params) {
    std::vector<SystemBand> bands;
    for (std::size_t index = 0; index < blocks.size();) {
        std::size_t end_index = index;
        if (index + 1 < blocks.size()) {
            const int gap = blocks[index + 1].begin - blocks[index].end;
            if (gap >= 0 && gap <= pair_gap) {
                end_index = index + 1;
            }
        }
        const Block* second = end_index == index ? nullptr : &blocks[end_index];
        if (auto band = make_band(gray, centers, blocks[index], second, margins, params)) {
            bands.push_back(std::move(*band));
        }
        index = end_index + 1;
    }
    return bands;
}

// 过滤顶部/底部被 UI 或残线切出来的“半系统”。贴边界的半条系统由拼接层按
// staff_lines/tab_lines 判断配对，这里不额外放宽，避免把残线伪检带进来。
// 布局识别（P2）要保留这类短带并按 clipped_* 标记，所以把过滤做成可选。
void drop_half_bands(std::vector<SystemBand>& bands, const SystemDetectParams& params) {
    if (!params.drop_half_bands || static_cast<int>(bands.size()) < params.low_band_min_count) {
        return;
    }
    std::vector<int> heights;
    heights.reserve(bands.size());
    for (const SystemBand& band : bands) {
        heights.push_back(band.y1 - band.y0);
    }
    std::sort(heights.begin(), heights.end());
    const int median = heights[heights.size() / 2];
    const int min_height =
        std::max(1, static_cast<int>(median * params.low_band_height_ratio));
    bands.erase(std::remove_if(bands.begin(), bands.end(),
                               [min_height](const SystemBand& band) {
                                   return band.y1 - band.y0 < min_height;
                               }),
                bands.end());
}

// 页高比例给主值，线距给下限：同一页在 1080p/4K 下比例项随页高变化，但下限仍跟谱线尺度走。
int spacing_floor(int spacing, double ratio, int floor_px) {
    return std::max(floor_px, static_cast<int>(std::lround(spacing * ratio)));
}

BandMargins proportional_margins(int page_height, const SystemDetectParams& params,
                                 int spacing) {
    BandMargins margins;
    margins.top =
        std::max(spacing_floor(spacing, 0.6, 1),
                 static_cast<int>(std::lround(page_height * params.top_margin_fraction)));
    margins.bottom =
        std::max(spacing_floor(spacing, 0.4, 1),
                 static_cast<int>(std::lround(page_height * params.bottom_margin_fraction)));
    return margins;
}

BandGaps proportional_gaps(int page_height, const SystemDetectParams& params, int spacing) {
    BandGaps gaps;
    gaps.block =
        std::max(spacing_floor(spacing, 1.6, 1),
                 static_cast<int>(std::lround(page_height * params.block_gap_fraction)));
    gaps.pair =
        std::max(spacing_floor(spacing, 4.6, 1),
                 static_cast<int>(std::lround(page_height * params.pair_gap_fraction)));
    return gaps;
}

} // namespace aiaomr::purify::detail
