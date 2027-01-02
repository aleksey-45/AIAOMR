#include "internal.hpp"

#include "../wzncc.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {

namespace {

// 白环四侧白比例（左/右/上/下，按符头主轴旋转后分侧）。
struct RingSides {
    double white[4]{1.0, 1.0, 1.0, 1.0};
};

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

// 模板中心初值；超出 raw 主门的候选再用模板椭圆内墨迹质心修正（附着符尾/连音弧会让峰值偏移
// 1–3px）。
void locate_measured_center(const CandidateContext& context, const HeadTemplate& head_template,
                            const cv::Rect& patch_rect, HeadObservation& observation,
                            bool extended) {
    observation.measured_width = head_template.image.cols;
    observation.measured_height = head_template.image.rows;
    observation.measured_cx = static_cast<double>(patch_rect.x) + head_template.image.cols / 2.0;
    observation.measured_cy = static_cast<double>(patch_rect.y) + head_template.image.rows / 2.0;
    if (!extended) {
        return;
    }
    const HeadFrame& frame = head_template.frame;
    const double a_px =
        std::max(1.0, static_cast<double>(std::lround(0.5 * frame.width_deg * context.deg)));
    const double b_px =
        std::max(1.0, static_cast<double>(std::lround(0.5 * frame.height_deg * context.deg)));
    const cv::Mat& ellipse =
        cached_ellipse_mask(context.masks, head_template.image.cols, head_template.image.rows,
                            head_template.image.cols / 2.0, head_template.image.rows / 2.0, a_px,
                            b_px, frame.angle_deg);
    const cv::Mat patch = context.binary(patch_rect);
    double sum_x = 0.0;
    double sum_y = 0.0;
    double count = 0.0;
    for (int py = 0; py < patch.rows; ++py) {
        const uint8_t* row = patch.ptr<uint8_t>(py);
        const uint8_t* mask_row = ellipse.ptr<uint8_t>(py);
        for (int px = 0; px < patch.cols; ++px) {
            if (row[px] != 0 && mask_row[px] != 0) {
                sum_x += px;
                sum_y += py;
                count += 1.0;
            }
        }
    }
    if (count >= 16.0) {
        observation.measured_cx = patch_rect.x + sum_x / count;
        observation.measured_cy = patch_rect.y + sum_y / count;
    }
}

// 已提前检出的 ♯/♭/♮ 字形框内不再出符头：♭ 的碗心也是“被墨围住的圆洞”，
// 形状与细空心头几乎一样（fixture night_dancer 实测），靠形状分不开；
// 但这些位置已经由 accidental_scan 占用，符头中心落进去必然是误检。
bool ring_position_allowed(const CandidateContext& context, const HeadObservation& observation) {
    if (context.ring_exemption == nullptr || context.ring_exemption->empty()) {
        return true;
    }
    const int mx = std::clamp(static_cast<int>(std::lround(observation.measured_cx)), 0,
                              context.ring_exemption->cols - 1);
    const int my = std::clamp(static_cast<int>(std::lround(observation.measured_cy)), 0,
                              context.ring_exemption->rows - 1);
    if (context.ring_exemption->at<uint8_t>(my, mx) != 0) {
        return false;
    }
    return true;
}

// Observation：一次性测出复核所需的全部量（不含接受/拒绝结论）；做决策只看 eval 表。
HeadObservation observe_candidate(const CandidateContext& context,
                                  const HeadTemplate& head_template, const cv::Rect& patch_rect,
                                  float score, const cv::Mat* ring_exemption_override,
                                  bool chord_member, bool chord_overlap) {
    HeadObservation observation;
    observation.group = head_template.group;
    observation.hollow_family = head_template.hollow_family;
    observation.raw_ncc = score;
    observation.chord_member = chord_member;
    observation.chord_overlap = chord_overlap;
    const double patch_cy = static_cast<double>(patch_rect.y) + patch_rect.height / 2.0;
    observation.off_staff_position =
        patch_cy < static_cast<double>(context.staff_lines.front()) - 0.75 * context.deg ||
        patch_cy > static_cast<double>(context.staff_lines.back()) + 0.75 * context.deg;
    // 观察只算决策/证据真正会读的量：实心 raw 已过主门（>=kSolidNccMin）时 interior 不进
    // trace 也不参与判定；raw<0.58 时 shape 只用于判断“能否被邻头豁免重核救回”，raw∈[0.58,
    // 0.72) 且 interior<0.85 时既不能过门也不会被重核救回（raw 不变），shape/ring 都不必算。
    // 这些量都不写 trace（decision.cpp 的 trace 标志只覆盖 family_ncc/interior/narrow/whole），
    // 被跳过时取默认值不会改变 accepted / trace 字节。
    bool need_ring = true;
    if (!head_template.hollow_family) {
        const bool raw_pass = observation.raw_ncc >= kSolidNccMin;
        if (!raw_pass) {
            observation.interior_ink =
                solid_interior_ink_ratio(context.binary, patch_rect, head_template, context.deg);
        }
        const bool extended_candidate = observation.raw_ncc >= kSolidCheckNccMin &&
                                        observation.interior_ink >= kSolidInteriorInkMin;
        need_ring = raw_pass || extended_candidate;
        // raw<0.58：shape_ok 决定重核是否可能（blocked 时直接判死）；raw>=0.58 且可过门/扩展时
        // 也要 shape。只有 raw∈[0.58,0.72) 且 interior<0.85 的必拒候选可以跳过。
        if (raw_pass || extended_candidate || observation.raw_ncc < kSolidCheckNccMin) {
            observation.solid_shape_ok =
                solid_enough(context.binary, patch_rect, head_template.frame, context.deg);
        }
    }
    const HeadCheckState checks = head_check_state(observation);
    locate_measured_center(context, head_template, patch_rect, observation,
                           checks.solid_extended || checks.hollow_extended);
    if (observation.hollow_family) {
        // 统计口径与旧实现一致：只有过族门/空心门的候选计入 hollow_checked；观察仍全量测量。
        if (context.stats != nullptr && (checks.raw_pass || checks.hollow_extended)) {
            ++context.stats->hollow_checked;
        }
        measure_hollow_geometry(context, head_template, patch_rect, observation);
    }
    if (need_ring) {
        RingSides sides;
        const cv::Mat* ring_exemption =
            ring_exemption_override != nullptr ? ring_exemption_override : context.ring_exemption;
        observation.ring_white_ratio = outer_ring_white_ratio(
            context.binary, context.line_mask, ring_exemption, observation.measured_cx,
            observation.measured_cy, observation.measured_width, observation.measured_height,
            head_template.frame.angle_deg, context.options.outer_ring_scale, &sides);
        observation.ring_side_min = std::min(sides.white[0], sides.white[1]);
        observation.ring_side_max = std::max(sides.white[0], sides.white[1]);
        observation.ring_position_ok = ring_position_allowed(context, observation);
    }
    return observation;
}

// Evidence：只把保留规则（trace=true）的检查行写进 B6 decision trace；等 symbols 回填 accepted。
void emit_head_traces(const CandidateContext& context, const HeadTemplate& head_template,
                      const HeadDecision& decision, const cv::Rect& patch_rect) {
    if (context.trace == nullptr) {
        return;
    }
    const common::Rect box{patch_rect.x, patch_rect.y, patch_rect.width, patch_rect.height};
    const std::string_view target = target_name(head_template.group);
    for (const RuleCheck& check : decision.checks) {
        if (!check.trace) {
            continue;
        }
        context.trace->push_back(head_trace(check, target, context.cell, box));
    }
}

} // namespace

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

// 负形：四分休止是细折线，墨迹填不满其凸包；实心符头应接近实心。只看 frame 椭圆内墨迹：
// 谱线/符干/连音弧穿过 patch 会拉长外接轮廓，使凸包实心度假性跌破门（BLSME patch 更大）。
// 无墨/低墨（无面积 >1 的轮廓）→ best_solidity=0 → 拒绝，不再默认放行。
bool solid_enough(const cv::Mat& binary, const cv::Rect& patch_rect, const HeadFrame& frame,
                  double deg) {
    const cv::Mat patch_bin = binary(patch_rect);
    cv::Mat mask = cv::Mat::zeros(patch_bin.size(), CV_8U);
    cv::ellipse(mask, cv::Point(patch_rect.width / 2, patch_rect.height / 2),
                cv::Size(std::max(1, static_cast<int>(std::lround(0.5 * frame.width_deg * deg))),
                         std::max(1, static_cast<int>(std::lround(0.5 * frame.height_deg * deg)))),
                frame.angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED);
    cv::Mat inside;
    cv::bitwise_and(patch_bin, mask, inside);
    std::vector<std::vector<cv::Point>> contours;
    cv::findContours(inside, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    double best_solidity = 0.0;
    for (const auto& contour : contours) {
        const double area = cv::contourArea(contour);
        if (area <= 1.0) {
            continue;
        }
        std::vector<cv::Point> hull;
        cv::convexHull(contour, hull);
        const double hull_area = cv::contourArea(hull);
        if (hull_area > 1.0) {
            best_solidity = std::max(best_solidity, area / hull_area);
        }
    }
    return best_solidity >= 0.62;
}

std::string_view target_name(TemplateGroup group) {
    switch (group) {
    case TemplateGroup::kSolid:
        return "notehead.filled";
    case TemplateGroup::kHollowSmall:
        return "notehead.hollow_small";
    case TemplateGroup::kHollowLarge:
        return "notehead.hollow_large";
    }
    return "notehead";
}

bool verify_candidate(const CandidateContext& context, const std::vector<HeadTemplate>& templates,
                      TemplateGroup group, const cv::Rect& patch_rect, Hit* hit,
                      const cv::Mat* ring_exemption, HeadDecision* decision_out, bool chord_member,
                      RetryHint* retry_hint, bool chord_overlap) {
    const std::size_t base = 2 * static_cast<std::size_t>(group);
    if (retry_hint != nullptr) {
        *retry_hint = RetryHint{};
    }
    // 复核：中心 ±2px 内对 2 个原生尺寸 verifier 原型各 matchTemplate 一次，取 max 为
    // prototype_score（各原型绝对尺度不同，不能 resize 到同一 patch 再比）。
    const int cx = patch_rect.x + patch_rect.width / 2;
    const int cy = patch_rect.y + patch_rect.height / 2;
    int best_index = -1;
    double best_score = -1.0;
    cv::Rect best_patch;
    cv::Mat response;
    for (int index = 0; index < 2; ++index) {
        const HeadTemplate& prototype = templates[base + static_cast<std::size_t>(index)];
        const int width = prototype.image.cols;
        const int height = prototype.image.rows;
        const int x0 = std::clamp(cx - width / 2 - 2, 0, std::max(0, context.ink.cols - width));
        const int y0 = std::clamp(cy - height / 2 - 2, 0, std::max(0, context.ink.rows - height));
        const int x1 = std::min(context.ink.cols, x0 + width + 4);
        const int y1 = std::min(context.ink.rows, y0 + height + 4);
        if (x1 - x0 < width || y1 - y0 < height) {
            continue; // 贴裁片边放不下更大原型：跳过该原型（proposal 原型仍可放）
        }
        cv::matchTemplate(context.ink(cv::Rect(x0, y0, x1 - x0, y1 - y0)), prototype.image,
                          response, cv::TM_CCOEFF_NORMED);
        double score = 0.0;
        cv::Point location;
        cv::minMaxLoc(response, nullptr, &score, nullptr, &location);
        if (score > best_score) {
            best_index = index;
            best_score = score;
            best_patch = cv::Rect(x0 + location.x, y0 + location.y, width, height);
        }
    }
    if (best_index < 0) {
        return false;
    }
    const HeadTemplate& head_template = templates[base + static_cast<std::size_t>(best_index)];
    // 空心候选族 raw<0.40 时无任何检查行进 trace、不可能接受/被重核救回（豁免不参与 raw）：
    // 直接判死，省掉空心几何测量与外圈白环扫描（决策与 trace 字节不变）。
    if (head_template.hollow_family && best_score < kHollowGeometryCheckNccMin) {
        return false;
    }
    if (retry_hint != nullptr) {
        // 之后所有失败重核调用（空心且 raw>=几何入口门）在 observe_candidate 里都会给
        // stats.hollow_checked +1；被剪掉的重核调用由 retry 循环补记。
        retry_hint->hollow_checked = head_template.hollow_family;
    }
    // 和弦重核：白环豁免了相邻已接受符头的墨，原型相关也按同一豁免重算（只算候选自己的
    // 可见墨）；raw 证据取整图与掩码两者的较大值。只对实心族且原 raw 低于实心内部墨入口门
    // (.58) 的候选启用：已过门（含 solid_interior 扩展）候选的 raw/confidence 不变，只有
    // 被邻头墨拖低、原本必拒的夹心候选才按自己的可见墨回到既有 raw 门槛（.58/.72 不变）。
    double raw_score = best_score;
    if (ring_exemption != nullptr && !ring_exemption->empty() && !head_template.hollow_family &&
        best_score < kSolidCheckNccMin) {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const cv::Rect rect(best_patch.x + dx, best_patch.y + dy, best_patch.width,
                                    best_patch.height);
                if (rect.x < 0 || rect.y < 0 || rect.br().x > context.ink.cols ||
                    rect.br().y > context.ink.rows) {
                    continue;
                }
                raw_score = std::max(raw_score, masked_zncc(context.ink(rect), head_template.image,
                                                            (*ring_exemption)(rect)));
            }
        }
    }
    const HeadObservation observation =
        observe_candidate(context, head_template, best_patch, static_cast<float>(raw_score),
                          ring_exemption, chord_member, chord_overlap);
    const HeadDecision decision = evaluate_head(observation, context.options);
    emit_head_traces(context, head_template, decision, best_patch);
    if (decision_out != nullptr) {
        *decision_out = decision;
    }
    if (!decision.accepted) {
        if (retry_hint != nullptr) {
            // 重核只可能经三条路翻盘：ring 门（和弦/邻头豁免）、实心 raw<0.58 由 masked_zncc
            // 抬高、和弦成员放宽侧白门。其余拒绝（shape/coverage/hole/whole/interior 不变）在
            // 后续轮次同样必拒，可永久跳过。hollow 的 tentative 也只在 rule_id=ring 时产生。
            bool possible = false;
            if (head_template.hollow_family) {
                possible = std::string_view(decision.rule_id) == "head.gate.ring";
            } else {
                possible = observation.solid_shape_ok &&
                           (best_score < kSolidCheckNccMin || observation.raw_ncc >= kSolidNccMin ||
                            observation.interior_ink >= kSolidInteriorInkMin);
            }
            retry_hint->possible = possible;
            if (possible) {
                const int cols = context.ink.cols;
                const int rows = context.ink.rows;
                int max_w = 0;
                int max_h = 0;
                for (const HeadTemplate& item : templates) {
                    max_w = std::max(
                        max_w,
                        item.hollow_family
                            ? std::max(3, static_cast<int>(std::lround(item.image.cols * 1.25)))
                            : item.image.cols);
                    max_h = std::max(
                        max_h,
                        item.hollow_family
                            ? std::max(3, static_cast<int>(std::lround(item.image.rows * 1.25)))
                            : item.image.rows);
                }
                int lo_x = patch_rect.x;
                int lo_y = patch_rect.y;
                int hi_x = patch_rect.br().x - 1;
                int hi_y = patch_rect.br().y - 1;
                const auto include = [&](int x0, int y0, int x1, int y1) {
                    lo_x = std::min(lo_x, x0);
                    lo_y = std::min(lo_y, y0);
                    hi_x = std::max(hi_x, x1);
                    hi_y = std::max(hi_y, y1);
                };
                const double ring_scale = context.options.outer_ring_scale;
                if (observation.measured_width >= 2.0 && observation.measured_height >= 2.0) {
                    const double rx = std::max(1.0, 0.5 * observation.measured_width * ring_scale);
                    const double ry = std::max(1.0, 0.5 * observation.measured_height * ring_scale);
                    include(std::clamp(static_cast<int>(std::floor(observation.measured_cx - rx)),
                                       0, cols - 1),
                            std::clamp(static_cast<int>(std::floor(observation.measured_cy - ry)),
                                       0, rows - 1),
                            std::clamp(static_cast<int>(std::ceil(observation.measured_cx + rx)), 0,
                                       cols - 1),
                            std::clamp(static_cast<int>(std::ceil(observation.measured_cy + ry)), 0,
                                       rows - 1));
                }
                // ring_position_allowed 读豁免图上的实测中心点。
                const int center_x =
                    std::clamp(static_cast<int>(std::lround(observation.measured_cx)), 0, cols - 1);
                const int center_y =
                    std::clamp(static_cast<int>(std::lround(observation.measured_cy)), 0, rows - 1);
                include(center_x, center_y, center_x, center_y);
                // chord_member_between / adjacent_to_accepted 读已接受头中心的窗口（中心像素在
                // 其椭圆内，故 occluder 掩码有像素）：x ±0.5·(patch.w+max_hit_w)，y
                // ±(patch.h+max_hit_h)。
                const double patch_cx = patch_rect.x + patch_rect.width / 2.0;
                const double patch_cy = patch_rect.y + patch_rect.height / 2.0;
                const double half_x = 0.5 * (patch_rect.width + max_w);
                const double half_y = patch_rect.height + max_h;
                include(std::clamp(static_cast<int>(std::floor(patch_cx - half_x)), 0, cols - 1),
                        std::clamp(static_cast<int>(std::floor(patch_cy - half_y)), 0, rows - 1),
                        std::clamp(static_cast<int>(std::ceil(patch_cx + half_x)), 0, cols - 1),
                        std::clamp(static_cast<int>(std::ceil(patch_cy + half_y)), 0, rows - 1));
                lo_x = std::clamp(lo_x, 0, cols - 1);
                lo_y = std::clamp(lo_y, 0, rows - 1);
                hi_x = std::clamp(hi_x, 0, cols - 1);
                hi_y = std::clamp(hi_y, 0, rows - 1);
                retry_hint->influence = cv::Rect(lo_x, lo_y, hi_x - lo_x + 1, hi_y - lo_y + 1);
            }
        }
        return false;
    }
    // 加权 ZNCC 只被 off-staff placement / extended evidence 消费；由 refine 按需补算
    // （同一模板/权重/线掩码/patch 与这里立即算逐位相同）。on-grid 非 extended 候选不算。
    *hit = Hit{static_cast<float>(observation.measured_cx),
               static_cast<float>(observation.measured_cy),
               static_cast<float>(decision.hollow ? observation.coverage : observation.raw_ncc),
               static_cast<float>(observation.raw_ncc),
               head_template.frame.angle_deg,
               head_template.frame.width_deg,
               head_template.frame.height_deg,
               decision.hollow,
               decision.extended,
               observation.measured_width,
               observation.measured_height,
               0.0f};
    hit->wz_patch = best_patch;
    hit->wz_template = static_cast<int>(base + best_index);
    return true;
}

} // namespace aiaomr::measure::detail::headscan
