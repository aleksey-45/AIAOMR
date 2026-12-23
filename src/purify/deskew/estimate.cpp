#include "estimate.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

// 倾斜估计在缩略图上做：0.01° 分辨率够用，速度与内存可控。
constexpr int kAnalysisMaxSide = 1600;
// 墨迹像素占比过低的图（空白/纯色）不估角度。
constexpr double kMinInkFraction = 0.0005;
constexpr double kMaxInkFraction = 0.60;
// 找正角后相对 0° 的投影提升下限；低于此认为没有可靠倾斜。
constexpr double kMinScoreGain = 0.02;
constexpr double kCoarseStep = 0.25;
constexpr double kMidStep = 0.05;
constexpr double kFineStep = 0.01;

// 给定二值阈值（gray < threshold 为墨）估角；不可靠/无墨返回 0.0。
double estimate_from_gray(const GrayImage& gray, int threshold, double limit) {
    if (threshold <= 0 || gray.empty()) {
        return 0.0;
    }
    const double area = static_cast<double>(gray.width) * static_cast<double>(gray.height);
    // 按列归组墨迹：每个角度对同一列的全部墨点施加同一个 shift，按列连续遍历省掉
    // 每像素一次 shifts[x] 查表；累进累加器的桶集合与逐墨点写法完全相同（整数加法可交换）。
    std::vector<int> column_start(static_cast<std::size_t>(gray.width) + 1, 0);
    for (int y = 0; y < gray.height; ++y) {
        const uint8_t* row = gray.pixels.data() + gray.index(0, y);
        for (int x = 0; x < gray.width; ++x) {
            if (row[x] < threshold) {
                ++column_start[static_cast<std::size_t>(x) + 1];
            }
        }
    }
    for (int x = 0; x < gray.width; ++x) {
        column_start[static_cast<std::size_t>(x) + 1] += column_start[static_cast<std::size_t>(x)];
    }
    const int ink_count = column_start.back();
    if (ink_count == 0) {
        return 0.0;
    }
    const double ink_fraction = static_cast<double>(ink_count) / area;
    if (ink_fraction < kMinInkFraction || ink_fraction > kMaxInkFraction) {
        return 0.0;
    }
    std::vector<int> column_ys(static_cast<std::size_t>(ink_count));
    std::vector<int> cursor(column_start.begin(), column_start.end() - 1);
    for (int y = 0; y < gray.height; ++y) {
        const uint8_t* row = gray.pixels.data() + gray.index(0, y);
        for (int x = 0; x < gray.width; ++x) {
            if (row[x] < threshold) {
                column_ys[static_cast<std::size_t>(cursor[static_cast<std::size_t>(x)]++)] = y;
            }
        }
    }

    const double center_x = static_cast<double>(gray.width - 1) / 2.0;
    const double offset =
        std::ceil(std::sin(limit * std::numbers::pi / 180.0) * center_x) + 2.0;
    const int offset_px = static_cast<int>(offset);
    const int acc_size =
        gray.height + static_cast<int>(offset) * 2;
    std::vector<int> shifts(static_cast<std::size_t>(gray.width), 0);
    std::vector<int32_t> accumulator;

    const auto score = [&](double deg) -> int64_t {
        const double radians = deg * std::numbers::pi / 180.0;
        const double sine = std::sin(radians);
        for (int x = 0; x < gray.width; ++x) {
            shifts[static_cast<std::size_t>(x)] =
                static_cast<int>(std::lround(-sine * (static_cast<double>(x) - center_x)));
        }
        accumulator.assign(static_cast<std::size_t>(acc_size), 0);
        for (int x = 0; x < gray.width; ++x) {
            const int shift = offset_px + shifts[static_cast<std::size_t>(x)];
            const int begin = column_start[static_cast<std::size_t>(x)];
            const int end = column_start[static_cast<std::size_t>(x) + 1];
            for (int index = begin; index < end; ++index) {
                const int y = column_ys[static_cast<std::size_t>(index)] + shift;
                ++accumulator[static_cast<std::size_t>(y)];
            }
        }
        int64_t sum = 0;
        for (const int32_t value : accumulator) {
            sum += static_cast<int64_t>(value) * value;
        }
        return sum;
    };

    const int64_t score_zero = score(0.0);
    if (score_zero <= 0) {
        return 0.0;
    }
    double best_deg = 0.0;
    int64_t best_score = score_zero;
    const auto consider = [&](double deg) {
        if (std::fabs(deg) > limit + 1e-9) {
            return;
        }
        const int64_t value = score(deg);
        if (value > best_score) {
            best_score = value;
            best_deg = deg;
        }
    };

    const int coarse_steps = static_cast<int>(std::floor(limit / kCoarseStep));
    for (int step = -coarse_steps; step <= coarse_steps; ++step) {
        consider(static_cast<double>(step) * kCoarseStep);
    }
    const auto refine = [&](double span, double step) {
        const double center = best_deg;
        const int steps = std::max(1, static_cast<int>(std::lround(span / step)));
        for (int index = -steps; index <= steps; ++index) {
            consider(center + static_cast<double>(index) * step);
        }
    };
    refine(kCoarseStep, kMidStep);
    refine(kMidStep, kFineStep);

    if (std::fabs(best_deg) < kFineStep / 2.0) {
        return 0.0;
    }
    if (static_cast<double>(best_score) <
        static_cast<double>(score_zero) * (1.0 + kMinScoreGain)) {
        return 0.0;
    }
    const double quantized = std::round(best_deg / kFineStep) * kFineStep;
    return std::clamp(quantized, -limit, limit);
}

} // namespace

Result<double> estimate_skew_deg(const common::Image& image, double max_deg) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    return estimate_skew_deg_from_gray(to_gray(image), max_deg);
}

Result<double> estimate_skew_deg_from_gray(const GrayImage& full_gray, double max_deg) {
    const double limit = std::clamp(std::fabs(max_deg), 0.1, 30.0);
    const GrayImage gray = downscale_gray(full_gray, kAnalysisMaxSide);
    if (gray.empty()) {
        return 0.0;
    }
    return estimate_from_gray(gray, otsu_threshold(gray), limit);
}

Result<std::vector<double>> estimate_skew_candidates(const common::Image& image, double max_deg,
                                                     std::span<const int> thresholds) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    std::vector<double> angles;
    if (thresholds.empty()) {
        return angles;
    }
    const double limit = std::clamp(std::fabs(max_deg), 0.1, 30.0);
    const GrayImage gray = downscale_gray(to_gray(image), kAnalysisMaxSide);
    if (gray.empty()) {
        return angles;
    }
    for (const int threshold : thresholds) {
        const double angle = estimate_from_gray(gray, threshold, limit);
        if (std::fabs(angle) < kFineStep / 2.0) {
            continue;
        }
        if (std::find(angles.begin(), angles.end(), angle) == angles.end()) {
            angles.push_back(angle);
        }
    }
    return angles;
}

} // namespace aiaomr::purify::detail
