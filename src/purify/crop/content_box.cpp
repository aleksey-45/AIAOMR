#include "content_box.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

// 投影统计在缩略图上做：内容框允许几个像素误差，换 5~10 倍速度。
constexpr int kAnalysisMaxSide = 2048;
// 边缘连续暗带（黑边/阴影/滚动条）的判据：整行/列过半像素是墨。
constexpr double kEdgeBandInkFraction = 0.5;
// 内容行/列判据：该行/列墨迹不少于该跨度的 0.2%。
constexpr double kContentInkFraction = 0.002;
// 全图墨迹下限：少于面积 0.05% 视为空白页。
constexpr double kMinGlobalInkFraction = 0.0005;

int first_ink(const std::vector<int>& counts, int begin, int end, int threshold) {
    for (int index = begin; index < end; ++index) {
        if (counts[static_cast<std::size_t>(index)] >= threshold) {
            return index;
        }
    }
    return -1;
}

int last_ink(const std::vector<int>& counts, int begin, int end, int threshold) {
    for (int index = end - 1; index >= begin; --index) {
        if (counts[static_cast<std::size_t>(index)] >= threshold) {
            return index;
        }
    }
    return -1;
}

}  // namespace

Result<common::Rect> find_content_box(const common::Image& image, double margin,
                                      const GrayImage* precomputed_gray) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    GrayImage owned_gray;
    if (precomputed_gray == nullptr) {
        owned_gray = to_gray(image);
        precomputed_gray = &owned_gray;
    }
    const GrayImage gray = downscale_gray(*precomputed_gray, kAnalysisMaxSide);
    if (gray.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed, "empty image for content box");
    }
    const int width = gray.width;
    const int height = gray.height;
    const int threshold = otsu_threshold(gray);
    if (threshold <= 0) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no ink: image is uniform or blank");
    }
    const common::Rect page{0, 0, width, height};
    InkCounts full = count_ink(gray, threshold, page);
    std::size_t total_ink = 0;
    for (const int value : full.rows) {
        total_ink += static_cast<std::size_t>(value);
    }
    const double area = static_cast<double>(width) * static_cast<double>(height);
    if (static_cast<double>(total_ink) < std::max(16.0, area * kMinGlobalInkFraction)) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no ink: content area is empty");
    }

    // 1) 去掉上下连续暗带（黑边/页眉条）。
    int top = 0;
    int bottom = height;
    const int row_edge_limit = static_cast<int>(width * kEdgeBandInkFraction);
    while (top < bottom && full.rows[static_cast<std::size_t>(top)] > row_edge_limit) {
        ++top;
    }
    while (bottom > top && full.rows[static_cast<std::size_t>(bottom - 1)] > row_edge_limit) {
        --bottom;
    }

    // 2) 去掉左右连续暗带（黑边/装订阴影/滚动条），只看上下暗带之间的行。
    // 上下没有暗带时 band 区域就是整页，直接复用 full 的投影。
    InkCounts band;
    if (top != 0 || bottom != height) {
        band = count_ink(gray, threshold, common::Rect{0, top, width, bottom - top});
    }
    const InkCounts& band_counts = (top == 0 && bottom == height) ? full : band;
    int left = 0;
    int right = width;
    const int col_edge_limit = static_cast<int>((bottom - top) * kEdgeBandInkFraction);
    while (left < right && band_counts.cols[static_cast<std::size_t>(left)] > col_edge_limit) {
        ++left;
    }
    while (right > left && band_counts.cols[static_cast<std::size_t>(right - 1)] > col_edge_limit) {
        --right;
    }

    // 3) 在去边后的区域里找显著内容行。
    const int content_width = right - left;
    const int content_span = bottom - top;
    if (content_width <= 0 || content_span <= 0) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no content after removing page borders");
    }
    // 左右没有暗带时 core 区域就是 band 区域，复用其行投影。
    InkCounts core;
    const std::vector<int>* core_rows = nullptr;
    if (left == 0 && right == width) {
        core_rows = &band_counts.rows;
    } else {
        core = count_ink(gray, threshold, common::Rect{left, top, content_width, content_span});
        core_rows = &core.rows;
    }
    const int row_threshold =
        std::max(2, static_cast<int>(std::lround(content_width * kContentInkFraction)));
    const int first_row = first_ink(*core_rows, 0, content_span, row_threshold);
    const int last_row = last_ink(*core_rows, 0, content_span, row_threshold);
    if (first_row < 0 || last_row < 0) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no content rows after projection");
    }

    // 4) 在内容行范围内找显著内容列。
    const int content_rows = last_row - first_row + 1;
    const int col_threshold =
        std::max(2, static_cast<int>(std::lround(content_rows * kContentInkFraction)));
    int first_col = -1;
    int last_col = -1;
    if (left == 0 && right == width) {
        // 内容行的列投影 = band 列投影去掉内容行上下方的行；只补扫这些边行再相减。
        std::vector<int> content_cols = band_counts.cols;
        const auto subtract_rows = [&](int begin_row, int row_count) {
            if (row_count <= 0) {
                return;
            }
            const InkCounts removed =
                count_ink(gray, threshold, common::Rect{0, begin_row, width, row_count});
            for (int x = 0; x < content_width; ++x) {
                content_cols[static_cast<std::size_t>(x)] -=
                    removed.cols[static_cast<std::size_t>(x)];
            }
        };
        subtract_rows(top, first_row);
        subtract_rows(top + last_row + 1, content_span - last_row - 1);
        first_col = first_ink(content_cols, 0, content_width, col_threshold);
        last_col = last_ink(content_cols, 0, content_width, col_threshold);
    } else {
        const InkCounts rows = count_ink(
            gray, threshold, common::Rect{left, top + first_row, content_width, content_rows});
        first_col = first_ink(rows.cols, 0, content_width, col_threshold);
        last_col = last_ink(rows.cols, 0, content_width, col_threshold);
    }
    if (first_col < 0 || last_col < 0) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no content columns after projection");
    }

    // 5) 映射回原图坐标并外扩 margin。
    const double sx = static_cast<double>(image.width) / static_cast<double>(gray.width);
    const double sy = static_cast<double>(image.height) / static_cast<double>(gray.height);
    common::Rect box =
        scale_rect(common::Rect{left + first_col, top + first_row, last_col - first_col + 1,
                                last_row - first_row + 1},
                   sx, sy, image.width, image.height);
    if (box.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed, "content box is empty");
    }
    const double margin_ratio = effective_content_margin(margin);
    const int margin_px = std::max(
        1, static_cast<int>(std::ceil(margin_ratio * std::max(image.width, image.height))));
    box = common::expand(box, margin_px, image.width, image.height);
    if (box.empty()) {
        return common::make_error(common::ErrorCode::kPurifyFailed, "content box collapsed");
    }
    return box;
}

}  // namespace aiaomr::purify::detail
