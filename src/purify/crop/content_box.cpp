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

Result<common::Rect> find_content_box(const common::Image& image, double margin) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    const GrayImage full_gray = to_gray(image);
    const GrayImage gray = downscale_gray(full_gray, kAnalysisMaxSide);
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
    const common::Rect band_roi{0, top, width, bottom - top};
    InkCounts band = count_ink(gray, threshold, band_roi);
    int left = 0;
    int right = width;
    const int col_edge_limit = static_cast<int>((bottom - top) * kEdgeBandInkFraction);
    while (left < right && band.cols[static_cast<std::size_t>(left)] > col_edge_limit) {
        ++left;
    }
    while (right > left && band.cols[static_cast<std::size_t>(right - 1)] > col_edge_limit) {
        --right;
    }

    // 3) 在去边后的区域里找显著内容行。
    const int content_width = right - left;
    const int content_span = bottom - top;
    if (content_width <= 0 || content_span <= 0) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no content after removing page borders");
    }
    const common::Rect core_roi{left, top, content_width, content_span};
    InkCounts core = count_ink(gray, threshold, core_roi);
    const int row_threshold =
        std::max(2, static_cast<int>(std::lround(content_width * kContentInkFraction)));
    const int first_row = first_ink(core.rows, 0, content_span, row_threshold);
    const int last_row = last_ink(core.rows, 0, content_span, row_threshold);
    if (first_row < 0 || last_row < 0) {
        return common::make_error(common::ErrorCode::kPurifyFailed,
                                  "no content rows after projection");
    }

    // 4) 在内容行范围内找显著内容列。
    const common::Rect rows_roi{left, top + first_row, content_width, last_row - first_row + 1};
    InkCounts rows = count_ink(gray, threshold, rows_roi);
    const int col_threshold =
        std::max(2, static_cast<int>(std::lround(rows_roi.height * kContentInkFraction)));
    const int first_col = first_ink(rows.cols, 0, content_width, col_threshold);
    const int last_col = last_ink(rows.cols, 0, content_width, col_threshold);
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
