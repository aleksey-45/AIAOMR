#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {

// 符头外侧必须有一圈白：排除谱线行后，椭圆环里的白像素比例不能太低。
// 横梁末端/交汇处是实心黑块，外圈仍被梁的墨迹占据，会在这里被拒。
bool outer_ring_is_white(const cv::Mat& binary, const cv::Mat& line_mask, const cv::Mat* exemption,
                         double cx, double cy, double width, double height, double angle_deg,
                         double scale, double min_white, RingSides* sides) {
    if (width < 2.0 || height < 2.0) {
        return true;
    }
    const double rx = std::max(1.0, 0.5 * width * scale);
    const double ry = std::max(1.0, 0.5 * height * scale);
    const double irx = std::max(0.5, 0.5 * width);
    const double iry = std::max(0.5, 0.5 * height);
    const double radians = angle_deg * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(radians);
    const double sn = std::sin(radians);
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - rx)));
    const int x1 = std::min(binary.cols - 1, static_cast<int>(std::ceil(cx + rx)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - ry)));
    const int y1 = std::min(binary.rows - 1, static_cast<int>(std::ceil(cy + ry)));
    int total = 0;
    int white = 0;
    int side_total[4] = {0, 0, 0, 0};
    int side_white[4] = {0, 0, 0, 0};
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            if (line_mask.at<uint8_t>(y, x) != 0) {
                continue;
            }
            // 已提前检出的 ♯/♭/♮ 字形区域：白环统计豁免（不把紧贴符头的临时记号墨迹
            // 当成梁/黑块拒绝符头）。
            if (exemption != nullptr && !exemption->empty() && exemption->at<uint8_t>(y, x) != 0) {
                continue;
            }
            const double dx = static_cast<double>(x) - cx;
            const double dy = static_cast<double>(y) - cy;
            const double lx = dx * cs + dy * sn;
            const double ly = -dx * sn + dy * cs;
            const double outer = (lx * lx) / (rx * rx) + (ly * ly) / (ry * ry);
            const double inner = (lx * lx) / (irx * irx) + (ly * ly) / (iry * iry);
            if (outer > 1.0 || inner <= 1.0) {
                continue;
            }
            ++total;
            const bool dark = binary.at<uchar>(y, x) != 0;
            if (!dark) {
                ++white;
            }
            // 侧别：0=左 1=右 2=上 3=下（旋转到符头主轴后按 lx/ly 符号分）。
            const int side = std::abs(lx) >= std::abs(ly) ? (lx < 0.0 ? 0 : 1) : (ly < 0.0 ? 2 : 3);
            ++side_total[side];
            if (!dark) {
                ++side_white[side];
            }
        }
    }
    if (sides != nullptr) {
        for (int i = 0; i < 4; ++i) {
            sides->white[i] =
                side_total[i] > 0 ? static_cast<double>(side_white[i]) / side_total[i] : 1.0;
            sides->total[i] = side_total[i];
        }
    }
    if (total < 20) {
        return true;
    }
    return static_cast<double>(white) / static_cast<double>(total) >= min_white;
}

// 加权 ZNCC：Σw(I−μI)(T−μT) / sqrt(Σw(I−μI)²·Σw(T−μT)²)。
// weight 是模板预生成的软权重图（墨 1.0、过渡 0.6、外环软带 0.2、更外围 0；空心头洞 0.5）；
// 谱线/结构行在复核时再降权（factor≈0.25），避免横穿符头的谱线把分数拉低或抬高。
double weighted_zncc(const cv::Mat& patch_ink, const cv::Mat& templ_image, const cv::Mat& weight,
                     const cv::Mat* line_mask_patch, double line_weight) {
    if (patch_ink.empty() || templ_image.size() != patch_ink.size() ||
        weight.size() != patch_ink.size()) {
        return 0.0;
    }
    double sum_w = 0.0;
    double sum_i = 0.0;
    double sum_t = 0.0;
    for (int y = 0; y < patch_ink.rows; ++y) {
        const float* ink_row = patch_ink.ptr<float>(y);
        const float* templ_row = templ_image.ptr<float>(y);
        const float* weight_row = weight.ptr<float>(y);
        const uint8_t* line_row =
            line_mask_patch != nullptr ? line_mask_patch->ptr<uint8_t>(y) : nullptr;
        for (int x = 0; x < patch_ink.cols; ++x) {
            double w = weight_row[x];
            if (line_row != nullptr && line_row[x] != 0) {
                w *= line_weight;
            }
            if (w <= 1e-4) {
                continue;
            }
            sum_w += w;
            sum_i += w * ink_row[x];
            sum_t += w * templ_row[x];
        }
    }
    if (sum_w <= 1e-6) {
        return 0.0;
    }
    const double mean_i = sum_i / sum_w;
    const double mean_t = sum_t / sum_w;
    double cov = 0.0;
    double var_i = 0.0;
    double var_t = 0.0;
    for (int y = 0; y < patch_ink.rows; ++y) {
        const float* ink_row = patch_ink.ptr<float>(y);
        const float* templ_row = templ_image.ptr<float>(y);
        const float* weight_row = weight.ptr<float>(y);
        const uint8_t* line_row =
            line_mask_patch != nullptr ? line_mask_patch->ptr<uint8_t>(y) : nullptr;
        for (int x = 0; x < patch_ink.cols; ++x) {
            double w = weight_row[x];
            if (line_row != nullptr && line_row[x] != 0) {
                w *= line_weight;
            }
            if (w <= 1e-4) {
                continue;
            }
            const double di = ink_row[x] - mean_i;
            const double dt = templ_row[x] - mean_t;
            cov += w * di * dt;
            var_i += w * di * di;
            var_t += w * dt * dt;
        }
    }
    const double denominator = std::sqrt(var_i * var_t);
    return denominator > 1e-12 ? cov / denominator : 0.0;
}

// 在候选附近 ±kShiftPx 内做 WZNCC 局部对齐取最大：matchTemplate 峰值常偏移 1–2px，
// 直接按峰值位置算会让真符头的内部墨与模板错位、WZNCC 被压低（实测 0.65–0.73）。
double weighted_zncc_best(const cv::Mat& ink, const cv::Mat& templ_image, const cv::Mat& weight,
                          const cv::Mat& line_mask, const cv::Rect& patch_rect,
                          double line_weight) {
    double best = 0.0;
    constexpr int kShift = 2;
    for (int dy = -kShift; dy <= kShift; ++dy) {
        for (int dx = -kShift; dx <= kShift; ++dx) {
            const cv::Rect rect(patch_rect.x + dx, patch_rect.y + dy, patch_rect.width,
                                patch_rect.height);
            if (rect.x < 0 || rect.y < 0 || rect.br().x > ink.cols || rect.br().y > ink.rows) {
                continue;
            }
            const cv::Mat line_patch = line_mask(rect);
            const double value =
                weighted_zncc(ink(rect), templ_image, weight, &line_patch, line_weight);
            best = std::max(best, value);
        }
    }
    return best;
}

// 模板椭圆内部实心墨占比：原始 NCC 因附着符尾/连音弧/横梁下降时，用它做旧救援回退
// （粘连八分/十六分符头内部仍接近全黑）。空心头内部是白，不会误救。
double solid_interior_ink_ratio(const cv::Mat& binary, const cv::Rect& patch_rect,
                                const HeadTemplate& templ, double deg) {
    if (patch_rect.width < 3 || patch_rect.height < 3) {
        return 0.0;
    }
    const double a = std::max(1.0, 0.5 * static_cast<double>(templ.width_deg) * deg);
    const double b = std::max(1.0, 0.5 * static_cast<double>(templ.height_deg) * deg);
    cv::Mat mask = cv::Mat::zeros(patch_rect.size(), CV_8U);
    cv::ellipse(mask, cv::Point(patch_rect.width / 2, patch_rect.height / 2),
                cv::Size(std::max(1, static_cast<int>(std::lround(a))),
                         std::max(1, static_cast<int>(std::lround(b)))),
                templ.angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED);
    const int total = cv::countNonZero(mask);
    if (total < 20) {
        return 0.0;
    }
    const cv::Mat patch = binary(patch_rect);
    cv::Mat ink_inside;
    cv::bitwise_and(patch, mask, ink_inside);
    return static_cast<double>(cv::countNonZero(ink_inside)) / total;
}

// 同模板族的相对 WZNCC 门（M4）：用本页已确认（raw NCC 过门）符头的 WZNCC 中位 × 比例
// 作主门；样本不足时退回绝对门（kSolidHeadWzMin/kWholeNoteWzMin）作为 fallback。
// 绝对门只作上界：相对门不会比旧门更严（避免丢召回），也不会低过下限 0.50。
double relative_wz_min(const HeadScanScratch& scratch, TemplateGroup group, double fallback) {
    constexpr std::size_t kMinSamples = 16;
    constexpr double kRelativeFraction = 0.80;
    constexpr double kAbsoluteFloor = 0.50;
    const auto& values = scratch.confirmed_wz[static_cast<std::size_t>(group)];
    if (values.size() < kMinSamples) {
        return fallback;
    }
    std::vector<float> sorted(values);
    const std::size_t middle = sorted.size() / 2;
    std::nth_element(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(middle),
                     sorted.end());
    const double median = sorted[middle];
    const double relative = kRelativeFraction * median;
    return std::clamp(relative, kAbsoluteFloor, fallback);
}

} // namespace aiaomr::measure::detail::headscan
