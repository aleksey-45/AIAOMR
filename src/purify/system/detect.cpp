#include "detect.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <utility>

namespace aiaomr::purify::detail {
namespace {

// V 拼接路径沿用的固定灰度阈值：抽取前就是这个值，改它会改变 V 拼接结果。
constexpr double kDarkThreshold = 170.0;
// 页高比例阈值的历史下限（抽取前常量）；布局路径不用它们，改用线距倍数。
constexpr int kMinBlockGapPx = 30;
constexpr int kMinPairGapPx = 60;
constexpr int kMinTopMarginPx = 12;
constexpr int kMinBottomMarginPx = 8;

struct Block {
    int begin{0};
    int end{0};
    int lines{0};
    std::size_t first_center{0};   // 块首线在 centers 中的下标；块内线连续
};

enum class BlockKind { kStaff, kTab, kOther };

// 结构判定路径的线块：自带线中心（合并缺弦块时会拼进邻块的线），并记录类型。
struct TypedBlock {
    std::vector<int> centers;
    BlockKind kind{BlockKind::kOther};

    int begin() const { return centers.front(); }
    int end() const { return centers.back(); }
    int lines() const { return static_cast<int>(centers.size()); }
};

struct BandMargins {
    int top{0};
    int bottom{0};
};

struct BandGaps {
    int block{0};
    int pair{0};
};

// 把页面按行投影成“线行”，再把相邻线行聚成每根线的中心 y（自上而下）。
// 线行/中心都为空表示这一页没有可用的乐谱线。dark_cut 由调用方给：
// V 拼接用固定阈值（行为不变），布局用自适应阈值（净化页线可能偏浅）。
std::vector<int> detect_line_centers(const GrayImage& gray, const SystemDetectParams& params,
                                     double dark_cut) {
    if (gray.empty()) {
        return {};
    }
    std::vector<int> row_line_pixels(static_cast<std::size_t>(gray.height), 0);
    for (int y = 0; y < gray.height; ++y) {
        int line_pixels = 0;
        for (int x = 0; x < gray.width; ++x) {
            if (static_cast<double>(gray.at(x, y)) < dark_cut) {
                ++line_pixels;
            }
        }
        row_line_pixels[static_cast<std::size_t>(y)] = line_pixels;
    }
    const int min_pixels =
        std::max(8, static_cast<int>(std::lround(gray.width * params.line_pixel_fraction)));
    std::vector<int> line_rows;
    for (int y = 0; y < gray.height; ++y) {
        if (row_line_pixels[static_cast<std::size_t>(y)] >= min_pixels) {
            line_rows.push_back(y);
        }
    }
    if (line_rows.size() < 4) {
        return {};
    }

    std::vector<int> centers;
    int cluster_begin = line_rows.front();
    int cluster_end = line_rows.front();
    for (std::size_t index = 1; index < line_rows.size(); ++index) {
        const int y = line_rows[index];
        if (y - cluster_end <= params.line_cluster_gap) {
            cluster_end = y;
        } else {
            centers.push_back((cluster_begin + cluster_end) / 2);
            cluster_begin = y;
            cluster_end = y;
        }
    }
    centers.push_back((cluster_begin + cluster_end) / 2);
    return centers;
}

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
    for (int y = band.y0; y < std::min(band.y1, band.y0 + top_strip); ++y) {
        for (int x = 0; x < gray.width; ++x) {
            band.top_ink += gray.at(x, y) < kDarkThreshold ? 1 : 0;
        }
    }
    for (int y = std::max(band.y0, band.y1 - bottom_strip); y < band.y1; ++y) {
        for (int x = 0; x < gray.width; ++x) {
            band.bottom_ink += gray.at(x, y) < kDarkThreshold ? 1 : 0;
        }
    }
}

// V 拼接路径的带：第一块 + 可选第二块，历史字段语义（staff_lines/tab_lines）。
// 第一块必定来自“首个未消费线块”；second 为空表示这条带只有一个线块。
std::optional<SystemBand> make_band(const GrayImage& gray, std::span<const int> centers,
                                    const Block& first, const Block* second,
                                    const BandMargins& margins,
                                    const SystemDetectParams& params) {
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
            centers.begin() +
                static_cast<std::ptrdiff_t>(second->first_center + second->lines));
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
    if (!params.drop_half_bands ||
        static_cast<int>(bands.size()) < params.low_band_min_count) {
        return;
    }
    std::vector<int> heights;
    heights.reserve(bands.size());
    for (const SystemBand& band : bands) {
        heights.push_back(band.y1 - band.y0);
    }
    std::sort(heights.begin(), heights.end());
    const int median = heights[heights.size() / 2];
    const int min_height = std::max(
        50, static_cast<int>(median * params.low_band_height_ratio));
    bands.erase(std::remove_if(bands.begin(), bands.end(),
                               [min_height](const SystemBand& band) {
                                   return band.y1 - band.y0 < min_height;
                               }),
                bands.end());
}

BandMargins proportional_margins(int page_height, const SystemDetectParams& params) {
    BandMargins margins;
    margins.top = std::max(
        kMinTopMarginPx,
        static_cast<int>(std::lround(page_height * params.top_margin_fraction)));
    margins.bottom = std::max(
        kMinBottomMarginPx,
        static_cast<int>(std::lround(page_height * params.bottom_margin_fraction)));
    return margins;
}

BandGaps proportional_gaps(int page_height, const SystemDetectParams& params) {
    BandGaps gaps;
    gaps.block = std::max(
        kMinBlockGapPx,
        static_cast<int>(std::lround(page_height * params.block_gap_fraction)));
    gaps.pair = std::max(
        kMinPairGapPx,
        static_cast<int>(std::lround(page_height * params.pair_gap_fraction)));
    return gaps;
}

// 估 staff 线距 s：对相邻中心差做直方图，取“计数足够的最小差值”作为基准，
// 再取 [base, ratio×base] 内全部 gap 的中位数，吸收 13/14 交替的真实线距。
// 每个系统 staff 块贡献 4 个等距 gap、TAB 块 3 个；staff→TAB 与系统间距计数少且更大，
// TAB 弦距（≈1.5s）比 staff 线距大，所以基准落在 staff 线距上。
// 退化（单个短块、计数都不够）时取全部 gap 的中位数。
int estimate_line_spacing(std::span<const int> centers, const SystemDetectParams& params) {
    if (centers.size() < 2) {
        return 0;
    }
    std::vector<int> gaps;
    gaps.reserve(centers.size() - 1);
    std::map<int, int> histogram;
    for (std::size_t index = 1; index < centers.size(); ++index) {
        const int gap = centers[index] - centers[index - 1];
        if (gap <= 0) {
            continue;
        }
        gaps.push_back(gap);
        ++histogram[gap];
    }
    if (gaps.empty()) {
        return 0;
    }
    int base = 0;
    for (const auto& [gap, count] : histogram) {
        if (count >= params.min_spacing_gap_count) {
            base = gap;
            break;
        }
    }
    if (base <= 0) {
        std::sort(gaps.begin(), gaps.end());
        const std::size_t middle = gaps.size() / 2;
        if (gaps.size() % 2 == 1) {
            return gaps[middle];
        }
        return (gaps[middle - 1] + gaps[middle]) / 2;
    }
    std::vector<int> cluster;
    for (const int gap : gaps) {
        if (gap >= base && static_cast<double>(gap) <= params.spacing_cluster_upper_ratio * base) {
            cluster.push_back(gap);
        }
    }
    std::sort(cluster.begin(), cluster.end());
    const std::size_t middle = cluster.size() / 2;
    if (cluster.size() % 2 == 1) {
        return cluster[middle];
    }
    return (cluster[middle - 1] + cluster[middle]) / 2;
}

// 布局路径的自适应灰度阈值：净化页的谱线可能被缩放成浅灰（170–200），固定 170 会漏线。
// 按像素直方图 p80 − offset 取阈值，与 skeleton 的 adaptive_cut 同口径。
double adaptive_layout_cut(const GrayImage& gray, const SystemDetectParams& params) {
    if (gray.empty()) {
        return params.layout_ink_cut_max;
    }
    std::array<std::size_t, 256> histogram{};
    for (const uint8_t value : gray.pixels) {
        ++histogram[value];
    }
    const auto target = static_cast<std::size_t>(
        static_cast<double>(gray.pixels.size()) * params.layout_ink_percentile);
    std::size_t accumulated = 0;
    int percentile_value = 255;
    for (int value = 0; value < 256; ++value) {
        accumulated += histogram[static_cast<std::size_t>(value)];
        if (accumulated >= target) {
            percentile_value = value;
            break;
        }
    }
    return std::clamp(static_cast<double>(percentile_value) - params.layout_ink_cut_offset,
                      params.layout_ink_cut_min, params.layout_ink_cut_max);
}

// 线中心序列相邻间距的中位数；少于 2 根线返回 0（无法判型）。
double median_spacing(std::span<const int> centers) {
    if (centers.size() < 2) {
        return 0.0;
    }
    std::vector<int> gaps;
    gaps.reserve(centers.size() - 1);
    for (std::size_t index = 1; index < centers.size(); ++index) {
        gaps.push_back(centers[index] - centers[index - 1]);
    }
    std::sort(gaps.begin(), gaps.end());
    const std::size_t middle = gaps.size() / 2;
    if (gaps.size() % 2 == 1) {
        return static_cast<double>(gaps[middle]);
    }
    return static_cast<double>(gaps[middle - 1] + gaps[middle]) / 2.0;
}

// 块的“类型”由自身等距程度判断：staff 线距≈s，TAB 弦距≈1.5s。
// 拼接页上 staff→TAB 的绝对间距会随帧缩放漂移，用块内比例判型比固定 gap 稳。
BlockKind classify_block(double median_gap, int spacing, const SystemDetectParams& params) {
    if (spacing <= 0) {
        return BlockKind::kOther;
    }
    const double ratio = median_gap / static_cast<double>(spacing);
    if (std::abs(ratio - 1.0) <= params.block_kind_tolerance) {
        return BlockKind::kStaff;
    }
    if (std::abs(ratio - params.tab_spacing_ratio) <= params.block_kind_tolerance) {
        return BlockKind::kTab;
    }
    return BlockKind::kOther;
}

// 结构判定路径的线块：保留 1 行块（缺弦 TAB 会被切成“2 行 + 1 行”），后面再拼回去。
std::vector<TypedBlock> raw_typed_blocks(std::span<const int> centers, int block_gap,
                                         int spacing, const SystemDetectParams& params) {
    std::vector<TypedBlock> blocks;
    if (centers.empty()) {
        return blocks;
    }
    TypedBlock current;
    current.centers.push_back(centers.front());
    const auto finish = [&]() {
        current.kind = classify_block(median_spacing(current.centers), spacing, params);
        blocks.push_back(std::move(current));
        current = TypedBlock{};
    };
    for (std::size_t index = 1; index < centers.size(); ++index) {
        const int y = centers[index];
        if (y - current.end() <= block_gap) {
            current.centers.push_back(y);
        } else {
            finish();
            current.centers.push_back(y);
        }
    }
    finish();
    return blocks;
}

// 缺弦切开的单线块并回相邻 tab 块；相邻 tab 块间距 ≤ tab_merge×s 时合并成一块。
std::vector<TypedBlock> build_typed_blocks(std::span<const int> centers, int spacing,
                                           const SystemDetectParams& params) {
    std::vector<TypedBlock> blocks = raw_typed_blocks(
        centers, static_cast<int>(std::lround(params.block_gap_line_spacings * spacing)),
        spacing, params);
    if (blocks.empty()) {
        return blocks;
    }
    // TAB-only 页：整页既没有 tab 型块、也没有 ≥staff_evidence_min_lines 的 staff 候选时，
    // 4 线等距块按 TAB 处理（TAB 谱 4 根弦；与截断到 4 线的 staff 无法再区分）。
    const bool has_tab =
        std::any_of(blocks.begin(), blocks.end(),
                    [](const TypedBlock& block) { return block.kind == BlockKind::kTab; });
    const bool has_full_staff =
        std::any_of(blocks.begin(), blocks.end(), [&params](const TypedBlock& block) {
            return block.kind == BlockKind::kStaff &&
                   block.lines() >= params.staff_evidence_min_lines;
        });
    if (!has_tab && !has_full_staff) {
        for (TypedBlock& block : blocks) {
            if (block.kind == BlockKind::kStaff && block.lines() <= 4) {
                block.kind = BlockKind::kTab;
            }
        }
    }
    const double merge_gap = params.tab_merge_line_spacings * spacing;
    std::vector<TypedBlock> merged;
    merged.reserve(blocks.size());
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        TypedBlock& block = blocks[index];
        if (block.kind == BlockKind::kOther && block.lines() == 1) {
            // 缺一根弦时 TAB 会裂成 2+1：单线块并到前一个 tab 块或后一个 tab 块。
            if (!merged.empty() && merged.back().kind == BlockKind::kTab &&
                static_cast<double>(block.begin() - merged.back().end()) <= merge_gap) {
                merged.back().centers.push_back(block.begin());
                continue;
            }
            if (index + 1 < blocks.size() && blocks[index + 1].kind == BlockKind::kTab &&
                static_cast<double>(blocks[index + 1].begin() - block.end()) <= merge_gap) {
                blocks[index + 1].centers.insert(blocks[index + 1].centers.begin(),
                                                 block.begin());
                continue;
            }
            continue;   // 孤立 1 行残线丢弃
        }
        if (!merged.empty() && block.kind == BlockKind::kTab &&
            merged.back().kind == BlockKind::kTab &&
            static_cast<double>(block.begin() - merged.back().end()) <= merge_gap) {
            merged.back().centers.insert(merged.back().centers.end(), block.centers.begin(),
                                         block.centers.end());
            continue;
        }
        merged.push_back(std::move(block));
    }
    return merged;
}

// 结构判定路径的带：staff 块 + 可选 tab 块（TAB-only 带只有 tab 块）。
std::optional<SystemBand> make_typed_band(const GrayImage& gray, const TypedBlock* staff,
                                          const TypedBlock* tab, const BandMargins& margins,
                                          const SystemDetectParams& params) {
    if (staff == nullptr && tab == nullptr) {
        return std::nullopt;
    }
    int top = std::numeric_limits<int>::max();
    int bottom = 0;
    if (staff != nullptr) {
        top = std::min(top, staff->begin());
        bottom = std::max(bottom, staff->end());
    }
    if (tab != nullptr) {
        top = std::min(top, tab->begin());
        bottom = std::max(bottom, tab->end());
    }
    SystemBand band;
    band.y0 = std::max(0, top - margins.top);
    band.y1 = std::min(gray.height, bottom + margins.bottom);
    band.first_line = top;
    band.staff_lines = staff != nullptr ? staff->lines() : 0;
    band.tab_lines = tab != nullptr ? tab->lines() : 0;
    if (staff != nullptr) {
        band.first_line_centers = staff->centers;
    }
    if (tab != nullptr) {
        band.second_line_centers = tab->centers;
    }
    if (band.y1 - band.y0 < params.min_band_height) {
        return std::nullopt;
    }
    accumulate_band_ink(band, gray);
    return band;
}

}  // namespace

std::vector<SystemBand> detect_system_bands(const GrayImage& gray,
                                            const SystemDetectParams& params) {
    const std::vector<int> centers = detect_line_centers(gray, params, kDarkThreshold);
    if (centers.empty()) {
        return {};
    }
    const BandGaps gaps = proportional_gaps(gray.height, params);
    const std::vector<Block> blocks = group_line_blocks(centers, gaps.block);
    if (blocks.empty()) {
        return {};
    }
    std::vector<SystemBand> bands = build_bands_by_gap(
        gray, centers, blocks, gaps.pair, proportional_margins(gray.height, params), params);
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
    const BandMargins margins = proportional_margins(gray.height, params);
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
                if (auto band = make_typed_band(gray, &block, tab, margins, params)) {
                    bands.push_back(std::move(*band));
                }
            }
            index = tab != nullptr ? next + 1 : index + 1;
            continue;
        }
        if (block.kind == BlockKind::kTab) {
            // 没有 staff 的 tab 块独立成带：TAB-only 页要能产出 rows=[kTab]。
            if (block.lines() >= params.min_first_block_lines) {
                if (auto band = make_typed_band(gray, nullptr, &block, margins, params)) {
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

}  // namespace aiaomr::purify::detail
