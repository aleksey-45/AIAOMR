#pragma once

// stitch/row/row_pack：行模式的页打包（行间留白 + 页高上限）与统计。
// 打包只消费已排好序的行、不改行内容；只在 src/purify/ 内部使用，不属于 public API。

#include <cstddef>
#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../internal/image_ops.hpp"
#include "../overlap.hpp"
#include "row_model.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {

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
