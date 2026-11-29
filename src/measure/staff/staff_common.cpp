#include "staff_common.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

// measure/staff 内部共用工具：灰度/二值/中位数/暗像素/字形墨图/框重叠。
// 这里只放多处复用的低层判定，不承载符头/符干的业务编排。

namespace aiaomr::measure::detail::staff {

cv::Mat to_gray(const common::Image& image) {
    cv::Mat canvas(image.height, image.width, CV_8UC1);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* source = image.row(y);
        uint8_t* target = canvas.ptr<uint8_t>(y);
        for (int x = 0; x < image.width; ++x) {
            if (image.channels == 1) {
                target[x] = source[x];
            } else {
                const int offset = x * image.channels;
                target[x] = static_cast<uint8_t>(
                    (static_cast<int>(source[offset]) + source[offset + 1] +
                     source[offset + 2]) /
                    3);
            }
        }
    }
    return canvas;
}

cv::Mat binary_ink(const cv::Mat& gray) {
    cv::Mat binary;
    cv::threshold(gray, binary, 0, 255, cv::THRESH_BINARY_INV | cv::THRESH_OTSU);
    return binary;
}

cv::Mat binary_ink_hysteresis(const cv::Mat& gray, double weak_ratio) {
    cv::Mat binary = cv::Mat::zeros(gray.size(), CV_8UC1);
    if (gray.empty()) {
        return binary;
    }
    cv::Mat scratch;
    const double otsu = cv::threshold(gray, scratch, 0, 255,
                                      cv::THRESH_BINARY_INV | cv::THRESH_OTSU);
    if (otsu <= 0.0) {
        return binary;
    }
    const int strong_threshold = std::max(1, static_cast<int>(std::lround(otsu)));
    const double ratio = std::clamp(weak_ratio, 0.0, 1.0);
    const int weak_threshold =
        std::min(255, static_cast<int>(std::lround(otsu + ratio * (255.0 - otsu))));
    std::vector<int> stack;
    stack.reserve(4096);
    const int cols = gray.cols;
    for (int y = 0; y < gray.rows; ++y) {
        const uint8_t* row = gray.ptr<uint8_t>(y);
        uint8_t* out = binary.ptr<uint8_t>(y);
        for (int x = 0; x < cols; ++x) {
            if (row[x] <= strong_threshold) {
                out[x] = 255;
                stack.push_back(y * cols + x);
            }
        }
    }
    static constexpr int kNeighborX[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static constexpr int kNeighborY[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    while (!stack.empty()) {
        const int index = stack.back();
        stack.pop_back();
        const int y = index / cols;
        const int x = index % cols;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kNeighborX[k];
            const int ny = y + kNeighborY[k];
            if (nx < 0 || ny < 0 || nx >= cols || ny >= gray.rows) {
                continue;
            }
            uint8_t& target = binary.at<uint8_t>(ny, nx);
            if (target == 0 && gray.at<uint8_t>(ny, nx) <= weak_threshold) {
                target = 255;
                stack.push_back(ny * cols + nx);
            }
        }
    }
    return binary;
}

double median(std::vector<double> values) {
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle),
                     values.end());
    if (values.size() % 2 == 1) {
        return values[middle];
    }
    const double upper = values[middle];
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle - 1),
                     values.end());
    return (values[middle - 1] + upper) / 2.0;
}

bool is_dark(const cv::Mat& binary, int x, int y) {
    if (x < 0 || y < 0 || x >= binary.cols || y >= binary.rows) {
        return false;
    }
    return binary.at<uint8_t>(y, x) != 0;
}

bool is_staff_line_row(int y, const std::vector<float>& staff_lines, double tol_px) {
    for (float line : staff_lines) {
        if (std::abs(static_cast<double>(y) - static_cast<double>(line)) <= tol_px) {
            return true;
        }
    }
    return false;
}

StaffLineThickness measure_staff_line_thickness_px(const cv::Mat& binary,
                                                   const std::vector<float>& staff_lines) {
    StaffLineThickness result;
    if (binary.empty() || staff_lines.empty()) {
        return result;
    }
    std::vector<float> sorted_lines = staff_lines;
    std::sort(sorted_lines.begin(), sorted_lines.end());
    // staff spacing = 相邻谱线行距中位（deg 的分母）。
    std::vector<double> gaps;
    for (std::size_t i = 1; i < sorted_lines.size(); ++i) {
        const double gap = static_cast<double>(sorted_lines[i]) -
                           static_cast<double>(sorted_lines[i - 1]);
        if (gap > 0.5) {
            gaps.push_back(gap);
        }
    }
    const double spacing = gaps.empty() ? 0.0 : median(gaps);
    if (spacing <= 0.0) {
        return result;
    }
    // 谱线光栅厚度上限：<=0.25×行距（更厚的竖向 run 是符干/符头穿过，不是谱线）。
    const int max_plausible =
        std::clamp(static_cast<int>(std::lround(0.25 * spacing)), 3, 8);
    const int radius = max_plausible;
    const int step = std::max(1, binary.cols / 160);
    std::vector<double> samples;
    samples.reserve(sorted_lines.size() * 40);
    for (float line : sorted_lines) {
        const int center = static_cast<int>(std::lround(line));
        for (int x = 0; x < binary.cols; x += step) {
            int seed = -1;
            for (int dy = -radius; dy <= radius; ++dy) {
                const int y = center + dy;
                if (is_dark(binary, x, y)) {
                    seed = y;
                    break;
                }
            }
            if (seed < 0) {
                continue;
            }
            int top = seed;
            while (top > 0 && is_dark(binary, x, top - 1)) {
                --top;
            }
            int bottom = seed;
            while (bottom + 1 < binary.rows && is_dark(binary, x, bottom + 1)) {
                ++bottom;
            }
            const int thickness = bottom - top + 1;
            if (thickness >= 1 && thickness <= max_plausible) {
                samples.push_back(static_cast<double>(thickness));
            }
        }
    }
    if (samples.size() < 8) {
        return result;
    }
    const double center = median(samples);
    // 近中位：丢弃仍偏厚的尾部（残留的符干/梁交叉），再取中位。
    std::vector<double> filtered;
    filtered.reserve(samples.size());
    const double lower = std::max(1.0, 0.5 * center);
    const double upper = std::min(static_cast<double>(max_plausible), 1.5 * center);
    for (double value : samples) {
        if (value >= lower && value <= upper) {
            filtered.push_back(value);
        }
    }
    result.px = filtered.empty() ? center : median(filtered);
    result.deg = result.px / spacing;
    result.samples = static_cast<int>(samples.size());
    return result;
}

StaffLineMaskParams staff_line_mask_params(const StaffLineThickness& thickness) {
    StaffLineMaskParams params;
    if (thickness.px <= 0.0) {
        return params;
    }
    params.tol_px = std::clamp(0.5 * thickness.px, 1.0, 4.0);
    params.max_thickness = std::clamp(
        std::max(3, static_cast<int>(std::lround(1.5 * thickness.px))), 3, 12);
    return params;
}

cv::Mat pure_staff_line_mask(const cv::Mat& binary, const std::vector<float>& staff_lines,
                             double tol_px, int max_thickness) {
    cv::Mat mask = cv::Mat::zeros(binary.rows, binary.cols, CV_8U);
    if (binary.empty() || staff_lines.empty()) {
        return mask;
    }
    if (tol_px <= 0.0 || max_thickness <= 0) {
        const StaffLineMaskParams params =
            staff_line_mask_params(measure_staff_line_thickness_px(binary, staff_lines));
        tol_px = params.tol_px;
        max_thickness = params.max_thickness;
    }
    if (max_thickness < 1) {
        return mask;
    }
    for (int y = 0; y < binary.rows; ++y) {
        if (!is_staff_line_row(y, staff_lines, tol_px)) {
            continue;
        }
        for (int x = 0; x < binary.cols; ++x) {
            if (!is_dark(binary, x, y)) {
                continue;
            }
            int top = y;
            while (top > 0 && is_dark(binary, x, top - 1)) {
                --top;
            }
            int bottom = y;
            while (bottom + 1 < binary.rows && is_dark(binary, x, bottom + 1)) {
                ++bottom;
            }
            if (bottom - top + 1 <= max_thickness) {
                mask.at<uint8_t>(y, x) = 255;
            }
        }
    }
    return mask;
}

cv::Mat glyph_ink_without_staff_lines(const cv::Mat& binary,
                                      const std::vector<float>& staff_lines) {
    const cv::Mat line_mask = pure_staff_line_mask(binary, staff_lines);
    cv::Mat glyph_ink = binary.clone();
    glyph_ink.setTo(0, line_mask);
    return glyph_ink;
}

double rect_overlap_ratio(const common::Rect& left, const common::Rect& right) {
    const int x0 = std::max(left.x, right.x);
    const int y0 = std::max(left.y, right.y);
    const int x1 = std::min(left.x1(), right.x1());
    const int y1 = std::min(left.y1(), right.y1());
    if (x1 <= x0 || y1 <= y0) {
        return 0.0;
    }
    const int overlap = (x1 - x0) * (y1 - y0);
    const int min_area = std::max(1, std::min(left.area(), right.area()));
    return static_cast<double>(overlap) / min_area;
}

}  // namespace aiaomr::measure::detail::staff
