#pragma once

// stitch/row/row_assembler：行模式组装器 RowAssembler 的完整声明与行模式打包接口。
// 实现按职责分布在 system_rows.cpp（收集/权威行/编排）与 row_fragments / row_coverage /
// row_residual / row_assembly；只在 src/purify/ 内部使用，不属于 public API。

#include <cstddef>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../internal/image_ops.hpp"
#include "../overlap.hpp"
#include "row_model.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {

// 单帧完整行 / 帧顶帧底切半行的观测特征：线数、墨迹、质量、内容 hash、竖线 x。
struct FragmentInfo {
    std::size_t frame{0};
    std::size_t band{0};
    enum class Kind { kComplete, kStaffPartial, kTabPartial } kind{Kind::kComplete};
    int staff_lines{0};
    int tab_lines{0};
    int number_ink{0};
    double quality{0.0};
    double ink_coverage{0.0};
    double ui_ratio{0.0};
    bool has_staff{false};
    bool has_tab{false};
    std::uint32_t content_hash{0};
    std::string observation_id;
    std::vector<int> barline_xs;
};

// 一个 partial 上下合并候选（Hungarian 分配前先算结构/质量/顺序打分）。
struct PairCandidate {
    std::size_t bottom_index{0};
    std::size_t top_index{0};
    RowCandidate row;
    double score{0.0};
    double barline_score{0.0};
    double layout_score{0.0};
    double frame_order_score{0.0};
    double quality_score{0.0};
    double ui_penalty{0.0};
};

// 行模式组装器：完整行权威 → partial 覆盖/配对 → 去重排序 → 打包成页。
class RowAssembler {
  public:
    RowAssembler(std::span<const common::Image> images_in, std::span<const Mask> masks_in,
                 const PurifyOptions& options_in, int* row_count_in)
        : images(images_in), masks(masks_in), options(options_in), row_count(row_count_in) {}

    StitchOutput run();

  private:
    bool collect();
    void authority();
    FragmentInfo build_fragment(const RowRef& ref, FragmentInfo::Kind kind);
    void coverage();
    int frame_position(std::size_t frame);
    void dedupe_and_order();
    void write_assembly_json();
    bool output_row_has_number(const RowCandidate& row);
    void generate_residual_candidates();
    std::optional<StitchOutput> merge_residual_candidates();
    void record_covered(std::size_t partial_index, const RowRef& partial, const RowRef& complete);
    // top partial 的全局槽位 = bottom 段长度 + 行内下标；统一入口避免调用方漏偏移。
    void record_covered_top(std::size_t top_index, const RowRef& partial, const RowRef& complete);
    void record_unmerged(std::size_t partial_index, const RowRef& partial,
                         const std::string& reason);
    const GrayImage& ensure_gray(std::size_t frame_index);
    std::string observation_id_of(std::size_t frame, std::size_t band);

    std::vector<FrameBands> frames;
    int page_width{0};
    int max_stitch_height{0};
    std::vector<GrayImage> grays;
    std::vector<uint8_t> gray_ready;
    std::vector<RowRef> complete_rows;
    std::vector<RowRef> bottom_fragments;
    std::vector<RowRef> top_fragments;
    std::size_t partial_total{0};
    RowLayoutPrior prior;
    int complete_tab_lines{0};
    std::vector<FragmentInfo> complete_fragments;
    std::vector<FragmentInfo> bottom_infos;
    std::vector<FragmentInfo> top_infos;
    common::Json assembly_fragments;
    std::map<std::pair<std::size_t, std::size_t>, std::string> observation_ids;

    std::vector<RowCandidate> complete_candidates;
    std::vector<RowCandidate> authoritative_complete;
    std::size_t authoritative_count{0};
    common::Json assembly_authoritative;

    std::vector<int> frame_order;
    std::vector<std::vector<int>> graph_dist;
    std::vector<uint8_t> covered_flags;
    std::vector<std::string> unmerged_reasons;
    std::vector<PurifyWarning> partial_warnings;
    int covered_count{0};
    int unmerged_count{0};
    common::Json assembly_decisions;
    std::vector<double> coverage_ncc;
    std::vector<double> coverage_number;
    std::vector<double> coverage_barline;
    std::vector<RowCandidate> merged_rows;
    int residual_total{0};
    int assembly_candidate_edges{0};
    int assembly_matched{0};
    int assembly_duplicates{0};
    std::vector<RowCandidate> rows;
    std::vector<std::pair<RowRef, RowRef>> duplicate_pairs;
    std::vector<std::size_t> residual_bottoms;
    std::vector<std::size_t> residual_tops;
    std::vector<PairCandidate> pair_candidates;
    int candidate_edges{0};
    std::span<const common::Image> images;
    std::span<const Mask> masks;
    const PurifyOptions& options;
    int* row_count;
    StitchOutput out;
};

// ---- 行模式打包（row_pack.cpp）----

// 打包阶段只需要的计数（summary warning 用），与组装决策解耦。
struct RowPackStats {
    std::size_t complete_rows{0};
    std::size_t merged_rows{0};
    std::size_t covered{0};
    std::size_t partial_total{0};
    std::size_t unmerged{0};
    std::size_t candidates{0};
    std::size_t rows{0};
};

// 行间留 kBandGapPx，页高受 page_max_side_px 限制；rows 必须是最终输出顺序。
void pack_rows_to_pages(const std::vector<RowCandidate>& rows, std::span<const FrameBands> frames,
                        std::span<const common::Image> images, std::span<const Mask> masks,
                        int page_width, int max_stitch_height, const RowPackStats& stats,
                        StitchOutput& out, int* row_count);

} // namespace aiaomr::purify::detail
