#include "internal.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {

// 空心头：在“与模板椭圆同心、1.25 倍大小”的椭圆里找被黑色围住的白色区域，
// 统计洞面积/覆盖率，并用填洞后椭圆内墨迹外接框修正实际头尺寸。
void measure_hollow_geometry(const CandidateContext& context, const HeadTemplate& head_template,
                             const cv::Rect& patch_rect, HeadObservation& observation) {
    const HeadFrame& frame = head_template.frame;
    const double a_px =
        std::max(1.0, static_cast<double>(std::lround(0.5 * frame.width_deg * context.deg)));
    const double b_px =
        std::max(1.0, static_cast<double>(std::lround(0.5 * frame.height_deg * context.deg)));
    const double ellipse_area = kPi * a_px * b_px;
    const int exp_w = std::max(3, static_cast<int>(std::lround(head_template.image.cols * 1.25)));
    const int exp_h = std::max(3, static_cast<int>(std::lround(head_template.image.rows * 1.25)));
    const int cx = patch_rect.x + head_template.image.cols / 2;
    const int cy = patch_rect.y + head_template.image.rows / 2;
    cv::Rect exp_rect(cx - exp_w / 2, cy - exp_h / 2, exp_w, exp_h);
    exp_rect &= cv::Rect(0, 0, context.binary.cols, context.binary.rows);
    if (exp_rect.width < 3 || exp_rect.height < 3) {
        return;
    }
    // 贴裁片边缘时 exp 区域会被裁小：椭圆中心按实际 patch 坐标换算。
    const double ecx = static_cast<double>(cx - exp_rect.x);
    const double ecy = static_cast<double>(cy - exp_rect.y);
    const cv::Rect local_rect(0, 0, exp_rect.width, exp_rect.height);
    cv::Mat exp_bin = context.binary(exp_rect).clone();
    // 骑线空心头：谱线的抗锯齿上沿可能比 Otsu 阈值亮（实测行灰 158 > 阈值 146），二值化后
    // 谱线只剩 1 行，洞的上/下半经缺墨行连通到外面 → 只统计到半个洞、coverage 掉到 ~0.69
    // 被拒（gallery bar75 中音和弦的两个空心符头）。谱线属于墨：按已测线位把线行
    // round(line_y)..+1（实测线墨总落在这两行）补成墨，让骑线空心头的两个半洞都被围住。
    for (const float line_y : context.staff_lines) {
        const int row = static_cast<int>(std::lround(line_y)) - exp_rect.y;
        for (int offset = 0; offset <= 1; ++offset) {
            if (row + offset >= 0 && row + offset < exp_bin.rows) {
                exp_bin.row(row + offset).setTo(cv::Scalar(255));
            }
        }
    }
    cv::Mat filled_patch = context.filled_buf(local_rect);
    const cv::Mat& exp_mask =
        cached_ellipse_mask(context.masks, exp_rect.width, exp_rect.height, ecx, ecy, 1.25 * a_px,
                            1.25 * b_px, frame.angle_deg);
    // 最多两个被墨围住白洞的面积和；洞面积比与形状统计都从这里来。
    const double enclosed_area =
        enclosed_whites_in_ellipse(exp_bin, exp_mask, &filled_patch, &observation.hole_stats);
    observation.hole_ratio = enclosed_area / std::max(1.0, ellipse_area);
    const cv::Mat& orig_mask = cached_ellipse_mask(context.masks, exp_rect.width, exp_rect.height,
                                                   ecx, ecy, a_px, b_px, frame.angle_deg);
    // 覆盖率 = 1 − 填洞后原椭圆内剩余白 / 椭圆面积。
    cv::Mat white_after = context.white_buf(local_rect);
    cv::compare(filled_patch, 0, white_after, cv::CMP_EQ);
    cv::Mat white_inside = context.white_inside_buf(local_rect);
    cv::bitwise_and(white_after, orig_mask, white_inside);
    observation.coverage =
        1.0 - static_cast<double>(cv::countNonZero(white_inside)) /
                  std::max(1.0, static_cast<double>(cv::countNonZero(orig_mask)));
    // 实际头尺寸：填洞后椭圆内墨迹的外接框（模板尺寸常偏小）。
    cv::Mat inside_ink = context.inside_ink_buf(local_rect);
    cv::bitwise_and(filled_patch, orig_mask, inside_ink);
    context.ink_points.clear();
    cv::findNonZero(inside_ink, context.ink_points);
    if (!context.ink_points.empty()) {
        const cv::Rect ink_box = cv::boundingRect(context.ink_points);
        observation.measured_width = ink_box.width;
        observation.measured_height = ink_box.height;
        observation.measured_cx = exp_rect.x + ink_box.x + ink_box.width / 2.0;
        observation.measured_cy = exp_rect.y + ink_box.y + ink_box.height / 2.0;
    }
}

} // namespace aiaomr::measure::detail::headscan
