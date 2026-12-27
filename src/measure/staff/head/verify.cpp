#include "internal.hpp"

#include "../wzncc.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {

// 符头外侧必须有一圈白：排除谱线行后，椭圆环里的白像素比例不能太低（门限由决策表按
// 是否救援选择）。返回白像素占比并写四侧比例；尺寸过小/样本 <20 按旧实现放行记 1.0。
double outer_ring_white_ratio(const cv::Mat& binary, const cv::Mat& line_mask,
                              const cv::Mat* exemption, double cx, double cy, double width,
                              double height, double angle_deg, double scale, RingSides* sides) {
    if (width < 2.0 || height < 2.0) {
        return 1.0;
    }
    const double rx = std::max(1.0, 0.5 * width * scale);
    const double ry = std::max(1.0, 0.5 * height * scale);
    const double irx = std::max(0.5, 0.5 * width);
    const double iry = std::max(0.5, 0.5 * height);
    const double radians = angle_deg * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(radians);
    const double sn = std::sin(radians);
    const double rx2 = rx * rx;
    const double ry2 = ry * ry;
    const double irx2 = irx * irx;
    const double iry2 = iry * iry;
    const bool has_exemption = exemption != nullptr && !exemption->empty();
    const int x0 = std::max(0, static_cast<int>(std::floor(cx - rx)));
    const int x1 = std::min(binary.cols - 1, static_cast<int>(std::ceil(cx + rx)));
    const int y0 = std::max(0, static_cast<int>(std::floor(cy - ry)));
    const int y1 = std::min(binary.rows - 1, static_cast<int>(std::ceil(cy + ry)));
    int total = 0;
    int white = 0;
    int side_total[4] = {0, 0, 0, 0};
    int side_white[4] = {0, 0, 0, 0};
    for (int y = y0; y <= y1; ++y) {
        // 谱线在符头处与墨相连时，pure line mask 会把它排除在外的竖 run 判为“非纯线”
        // （竖 run 超过线厚），整条谱线行因此被计入白环。和音符相切/相邻的 in-space
        // 符头（尤其和弦）会因此掉到 side white 门下。line_mask 只可能落在谱线行上：
        // 本行只要还有被认作纯谱线的像素，就视为谱线行整行跳过。
        bool staff_line_row = false;
        const uint8_t* line_row = line_mask.ptr<uint8_t>(y);
        for (int x = x0; x <= x1; ++x) {
            if (line_row[x] != 0) {
                staff_line_row = true;
                break;
            }
        }
        if (staff_line_row) {
            continue;
        }
        const uint8_t* binary_row = binary.ptr<uint8_t>(y);
        const uint8_t* exemption_row = has_exemption ? exemption->ptr<uint8_t>(y) : nullptr;
        for (int x = x0; x <= x1; ++x) {
            // 已提前检出的 ♯/♭/♮ 字形区域：白环统计豁免（不把紧贴符头的临时记号墨迹
            // 当成梁/黑块拒绝符头）。
            if (exemption_row != nullptr && exemption_row[x] != 0) {
                continue;
            }
            const double dx = static_cast<double>(x) - cx;
            const double dy = static_cast<double>(y) - cy;
            const double lx = dx * cs + dy * sn;
            const double ly = -dx * sn + dy * cs;
            const double outer = (lx * lx) / rx2 + (ly * ly) / ry2;
            const double inner = (lx * lx) / irx2 + (ly * ly) / iry2;
            if (outer > 1.0 || inner <= 1.0) {
                continue;
            }
            ++total;
            const bool dark = binary_row[x] != 0;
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
        }
    }
    if (total < 20) {
        return 1.0;
    }
    return static_cast<double>(white) / static_cast<double>(total);
}

// 在候选附近 ±kShiftPx 内做 WZNCC 局部对齐取最大：matchTemplate 峰值常偏移 1–2px，
// 直接按峰值位置算会让真符头的内部墨与模板错位、WZNCC 被压低（实测 0.65–0.73）。
// 对齐策略留在符头侧（±2px 取最大），分数公式统一走 wzncc::weighted_zncc。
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
                wzncc::weighted_zncc(ink(rect), templ_image, weight, &line_patch, line_weight);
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
    const HeadFrame& frame = templ.frame;
    const double a = std::max(1.0, 0.5 * static_cast<double>(frame.width_deg) * deg);
    const double b = std::max(1.0, 0.5 * static_cast<double>(frame.height_deg) * deg);
    cv::Mat mask = cv::Mat::zeros(patch_rect.size(), CV_8U);
    cv::ellipse(mask, cv::Point(patch_rect.width / 2, patch_rect.height / 2),
                cv::Size(std::max(1, static_cast<int>(std::lround(a))),
                         std::max(1, static_cast<int>(std::lround(b)))),
                frame.angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED);
    const int total = cv::countNonZero(mask);
    if (total < 20) {
        return 0.0;
    }
    const cv::Mat patch = binary(patch_rect);
    cv::Mat ink_inside;
    cv::bitwise_and(patch, mask, ink_inside);
    return static_cast<double>(cv::countNonZero(ink_inside)) / total;
}

// 掩码 ZNCC：只用 exclusion==0 的像素（相邻已接受符头椭圆之外）算零均值归一化相关。
// 和弦重核用：模板原始 NCC 被紧邻邻头的墨拖低时，按候选自己的可见墨重算原型相关；
// 阈值/门不变，只是证据不再把已接受邻头算进去。样本不足/方差为零返回 0。
double masked_zncc(const cv::Mat& patch, const cv::Mat& templ_image, const cv::Mat& exclusion) {
    if (patch.size() != templ_image.size() || patch.size() != exclusion.size()) {
        return 0.0;
    }
    double sum_p = 0.0;
    double sum_t = 0.0;
    double sum_pp = 0.0;
    double sum_tt = 0.0;
    double sum_pt = 0.0;
    int count = 0;
    for (int y = 0; y < patch.rows; ++y) {
        const float* patch_row = patch.ptr<float>(y);
        const float* templ_row = templ_image.ptr<float>(y);
        const uint8_t* excl_row = exclusion.ptr<uint8_t>(y);
        for (int x = 0; x < patch.cols; ++x) {
            if (excl_row[x] != 0) {
                continue;
            }
            const double p = patch_row[x];
            const double t = templ_row[x];
            sum_p += p;
            sum_t += t;
            sum_pp += p * p;
            sum_tt += t * t;
            sum_pt += p * t;
            ++count;
        }
    }
    if (count < 16) {
        return 0.0;
    }
    const double n = static_cast<double>(count);
    const double numerator = n * sum_pt - sum_p * sum_t;
    const double var_p = n * sum_pp - sum_p * sum_p;
    const double var_t = n * sum_tt - sum_t * sum_t;
    const double denominator = std::sqrt(std::max(0.0, var_p) * std::max(0.0, var_t));
    if (denominator <= 1e-12) {
        return 0.0;
    }
    return numerator / denominator;
}

} // namespace aiaomr::measure::detail::headscan
