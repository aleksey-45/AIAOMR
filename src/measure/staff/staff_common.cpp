#include "staff_common.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <system_error>
#include <thread>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

// measure/staff 内部共用工具：灰度/二值/中位数/暗像素/字形墨图/框重叠。
// 这里只放多处复用的低层判定，不承载符头/符干的业务编排。

namespace aiaomr::measure::detail::staff {
namespace {

// 相邻对并行期间把 OpenCV 池收到 1（外层已按对铺满 worker；join 后恢复预算）。与 measure
// api/parallel_cells.hpp 的 Scoped 同口径；此处放本地避免 staff/shared → api 的越层 include。
class ScopedOpenCvSingleThread {
  public:
    ScopedOpenCvSingleThread() : previous_(cv::getNumThreads()) {
        if (previous_ != 1) {
            cv::setNumThreads(1);
        }
    }
    ~ScopedOpenCvSingleThread() {
        if (previous_ != 1) {
            cv::setNumThreads(previous_);
        }
    }
    ScopedOpenCvSingleThread(const ScopedOpenCvSingleThread&) = delete;
    ScopedOpenCvSingleThread& operator=(const ScopedOpenCvSingleThread&) = delete;

  private:
    int previous_{1};
};

} // namespace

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
        const double gap =
            static_cast<double>(sorted_lines[i]) - static_cast<double>(sorted_lines[i - 1]);
        if (gap > 0.5) {
            gaps.push_back(gap);
        }
    }
    const double spacing = gaps.empty() ? 0.0 : median(gaps);
    if (spacing <= 0.0) {
        return result;
    }
    // 谱线光栅厚度上限：<=0.25×行距（更厚的竖向 run 是符干/符头穿过，不是谱线）。
    const int max_plausible = std::max(1, static_cast<int>(std::lround(0.25 * spacing)));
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
    params.max_thickness =
        std::clamp(std::max(3, static_cast<int>(std::lround(1.5 * thickness.px))), 3, 12);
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
        const uint8_t* row = binary.ptr<uint8_t>(y);
        uint8_t* mask_row = mask.ptr<uint8_t>(y);
        for (int x = 0; x < binary.cols; ++x) {
            if (row[x] == 0) {
                continue;
            }
            // 只需判定竖向 run 是否 <= max_thickness：走到上限即可停（厚符干/梁不必走完整条）。
            int count = 1;
            for (int top = y - 1;
                 top >= 0 && count <= max_thickness && binary.at<uint8_t>(top, x) != 0; --top) {
                ++count;
            }
            for (int bottom = y + 1; bottom < binary.rows && count <= max_thickness &&
                                     binary.at<uint8_t>(bottom, x) != 0;
                 ++bottom) {
                ++count;
            }
            if (count <= max_thickness) {
                mask_row[x] = 255;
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

common::Rect ink_bounding_rect(const cv::Mat& binary) {
    if (binary.empty()) {
        return {};
    }
    int top = 0;
    int bottom = binary.rows - 1;
    int left = 0;
    int right = binary.cols - 1;
    while (top <= bottom && cv::countNonZero(binary.row(top)) == 0) {
        ++top;
    }
    while (bottom >= top && cv::countNonZero(binary.row(bottom)) == 0) {
        --bottom;
    }
    while (left <= right && cv::countNonZero(binary.col(left)) == 0) {
        ++left;
    }
    while (right >= left && cv::countNonZero(binary.col(right)) == 0) {
        --right;
    }
    if (top > bottom || left > right) {
        return {};
    }
    return common::Rect{left, top, right - left + 1, bottom - top + 1};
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

void parallel_for_pairs(std::size_t pairs, const std::function<void(std::size_t)>& body) {
    if (pairs == 0) {
        return;
    }
    const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
    unsigned threads = std::min(hardware, 8u);
    if (const char* env = std::getenv("AIAOMR_THREADS")) {
        const char* end = env + std::strlen(env);
        int parsed = 0;
        const auto result = std::from_chars(env, end, parsed);
        if (result.ec == std::errc{} && result.ptr == end && parsed > 0) {
            threads = std::min(static_cast<unsigned>(parsed), hardware);
        } else {
            std::cerr << "aiaomr: warning: invalid AIAOMR_THREADS=\"" << env
                      << "\" (expected positive integer); using " << threads << " threads\n";
        }
    }
    threads = std::min<unsigned>(threads, static_cast<unsigned>(std::max<std::size_t>(1, pairs)));
    if (threads <= 1) {
        for (std::size_t index = 0; index < pairs; ++index) {
            body(index);
        }
        return;
    }
    const ScopedOpenCvSingleThread opencv_scope;
    std::atomic<std::size_t> next{0};
    const auto worker = [&]() {
        for (std::size_t index = next.fetch_add(1, std::memory_order_relaxed); index < pairs;
             index = next.fetch_add(1, std::memory_order_relaxed)) {
            body(index);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(threads - 1);
    for (unsigned worker_index = 1; worker_index < threads; ++worker_index) {
        pool.emplace_back(worker);
    }
    // 调用线程参与取对：少建一个线程，主线程不空等。
    worker();
    for (std::thread& thread : pool) {
        thread.join();
    }
}

} // namespace aiaomr::measure::detail::staff
