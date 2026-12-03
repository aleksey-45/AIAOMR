#pragma once

// stitch/row/row_model：行模式（row_mode）的共享数据模型与跨 TU 内部函数声明。
// 行模式拼接（切行 → partial 跨帧合并 → 内容去重 → 打包成页）按职责拆到 row_geometry /
// row_fragments / row_dedupe / row_pairing / row_coverage / row_residual / row_pack /
// row_assembly，本头只放这些 TU 共用的类型与函数声明；不属于 public API。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../internal/image_ops.hpp"
#include "../overlap.hpp"
#include "../system.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {

// 完整行的最少五线数 / TAB 弦数；号行条与重叠判据的尺寸都按行结构归一。
inline constexpr int kRowCompleteStaffLines = 5;
inline constexpr int kRowMinTabLines = 3;
// 行去重阈值：内容 NCC + 号行 NCC；号行被帧边切掉的一侧只用内容 NCC。
inline constexpr double kRowDupContentNcc = 0.90;
inline constexpr double kRowDupNumberNcc = 0.82;
inline constexpr double kRowDupClippedContentNcc = 0.93;

struct RowRef {
    std::size_t frame{0};
    std::size_t band{0};
};

// 行模式里的一行：单帧完整行，或两帧 partial 上下合并出来的完整行。
// 合并行坐标以上帧为准：上帧取 [upper_y0, upper_frame.height)，下帧从 lower_skip 取到
// lower_end；lower_shift = 下帧第 0 行在上帧坐标里的行号。
struct RowCandidate {
    std::size_t frame{0};
    std::size_t band{0};
    bool merged{false};
    std::size_t lower_frame{0};
    std::size_t lower_band{0};
    int upper_y0{0};
    int lower_skip{0};
    int lower_end{0};
    int lower_shift{0};
    std::vector<MergePart> merged_from;
    SystemBand meta;  // 合并行：样本坐标（y0=0）里的行结构
    GrayImage sample; // 合并行：合成灰度样本（去重用）
    double confidence{1.0};
};

// partial 合并用的行布局先验：五线线距、TAB 弦距、staff1→tab1 距离、常见 TAB 弦数、
// 参考行高。全部取完整行的中位数/众数，同一份谱面内稳定。
struct RowLayoutPrior {
    double staff_spacing{0.0};
    double tab_spacing{0.0};
    double staff_to_tab{0.0};
    int tab_lines{0};
    int height{0};
    bool valid{false};
};

// ---- 跨 TU 的内部自由函数（实现分布在 row_*.cpp）----

// 稳定 ID 与内容 hash（只进诊断 JSON，不参与判定）。
std::uint32_t content_hash_bytes(const std::vector<uint8_t>& bytes);
std::string hex8(std::uint32_t value);

// 号行（印刷小节号）结构证据：条带墨迹率、是否被帧边切、合并行的顶部条带。
bool number_row_strip_ink_present(const GrayImage& sample, int strip_rows, long ink);
bool number_row_not_clipped(const SystemBand& band, double staff_spacing);
bool merged_row_has_number_strip(const GrayImage& sample, int merged_height, long top_ink);
bool band_is_complete_row(const SystemBand& band);

// 行内容/号行去重：结构一致 + 内容 NCC + 号行 NCC，每组保留更完整的一版。
std::vector<RowCandidate>
dedupe_rows(const std::vector<FrameBands>& frames, const std::vector<RowCandidate>& rows,
            std::vector<PurifyWarning>& warnings,
            std::vector<std::vector<RowRef>>* groups_out = nullptr,
            std::vector<std::pair<RowRef, RowRef>>* duplicate_pairs_out = nullptr,
            std::vector<double>* duplicate_ncc_out = nullptr, double staff_spacing = 0.0);

// 行布局先验（五线线距 / TAB 弦距 / staff1→tab1 / 行高 / 弦数）。
RowLayoutPrior estimate_row_prior(const std::vector<FrameBands>& frames,
                                  const std::vector<RowRef>& complete_rows);
std::vector<int> drop_edge_centers(const std::vector<int>& centers);

// partial 上下合并候选 → RowCandidate；结构/几何/竖线校验任一不过返回 nullopt（不猜）。
std::optional<RowCandidate> plan_partial_merge(const std::vector<FrameBands>& frames,
                                               std::span<const common::Image> images,
                                               const std::vector<GrayImage>& grays,
                                               std::size_t upper_frame, std::size_t upper_band,
                                               std::size_t lower_frame, std::size_t lower_band,
                                               const RowLayoutPrior& prior);

// 帧顺序（按画面内容而不是文件名）与帧重叠图/图距离（候选剪枝用）。
std::vector<int> estimate_frame_order(std::span<const common::Image> images, double min_overlap);
std::vector<std::vector<int>> build_overlap_graph(const std::vector<FrameBands>& frames,
                                                  const std::vector<int>& frame_order);
std::vector<std::vector<int>> graph_distances(const std::vector<std::vector<int>>& adjacency);

// 两条竖线（小节线）x 序列的匹配率：同一行的强证据。
double barline_x_match_score(const std::vector<int>& a, const std::vector<int>& b);

} // namespace aiaomr::purify::detail
