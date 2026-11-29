#include "head_scan.hpp"

#include "staff_common.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {
namespace {



// 空心头验收：洞面积占模板椭圆面积的比例区间（二分/全音符分别标定）+ 填洞后覆盖率下限。
constexpr double kHalfHoleRatioMin = 0.35;
constexpr double kHalfHoleRatioMax = 0.62;
constexpr double kWholeHoleRatioMin = 0.20;
constexpr double kWholeHoleRatioMax = 0.48;
constexpr double kHollowCoverageMin = 0.80;
// 家族 NCC 门：实心椭圆模板 / 空心环模板。空心环 NCC 实测真值 p25≈0.73、med≈0.76，
// 取 0.55 作下限，后面还有洞比例/覆盖率/形状闸。
constexpr double kSolidNccMin = 0.72;
constexpr double kHollowNccMin = 0.55;
// 细/淡空心头的填洞覆盖率会略低于硬门（实测 0.78–0.80）；只在这个 0.02 窄带里放宽，
// 并要求主洞形状是干净的椭圆环（梁隙/旗湾形状不满足，实测 aspect<=2.2、circularity>=0.68）。
constexpr double kHollowCoverageRescueMin = 0.78;
constexpr double kHollowShapeAspectMax = 2.2;
constexpr double kHollowShapeCircularityMin = 0.65;
// 梁间/梁端白隙的主洞是细长条/碎边（aspect 3–5、circularity 0.3–0.45）。
constexpr double kHollowMaxHoleAspect = 3.0;
constexpr double kHollowMinHoleCircularity = 0.55;
// 加权 ZNCC 复核门（校准见 docs/spec/measure_spec.md）：候选生成仍用 raw NCC 低门 0.35；
// raw 不过家族硬门时用 WZNCC 复核。低清/粘连实心符头 WZNCC 实测 0.83–0.93、全音符环
// 0.80–0.90；梁端/黑块/休止折线 <0.75。谱线行在 WZNCC 内降权到 0.25。
constexpr double kWzLineWeight = 0.25;
// 校准（真实裁片；实心/空心族）：粘连实心头 WZNCC 0.68–0.73；清晰扫描假候选 ≤0.67、
// 视频假候选 ≤0.58。全音符环真值 0.52–0.53，假候选 ≤0.51。阈值取分离区间中位：
// 实心 0.68、空心 0.52；更弱候选由族内相对门 + 几何比闸兜底。
constexpr double kSolidHeadWzMin = 0.68;
constexpr double kWholeNoteWzMin = 0.52;
// raw NCC 回退救援（相对门样本不足时仍保留）：实心要求 raw≥0.58 且椭圆内部实心墨≥0.85；
// 空心只救 0.40 以上的环候选，再叠几何闸。
constexpr double kSolidRescueNccMin = 0.58;
constexpr double kSolidInteriorInkMin = 0.85;
constexpr double kHollowGeometryRescueNccMin = 0.40;
// 谱线外符头救援：椭圆内部实心墨阈值（休止钩/梁端内部发白，过不了）。
constexpr double kOffStaffInteriorInkMin = 0.86;
constexpr double kHollowRescueMinMeasuredAspect = 1.2;
constexpr double kHollowRescueMaxMeasuredAspect = 2.6;
// 救援候选外圈白环会被附着墨迹占一部分，用更松下限；WZNCC 已负责结构判断。
constexpr double kSolidRescueRingWhiteMin = 0.30;
constexpr double kHollowLargeRescueCoverageMin = 0.82;
constexpr double kHollowLargeRescueCircularityMin = 0.75;
constexpr double kHollowLargeRescueCentroidOffsetMax = 1.3;

// 符头外侧必须有一圈白：排除谱线行后，椭圆环里的白像素比例不能太低。
// 横梁末端/交汇处是实心黑块，外圈仍被梁的墨迹占据，会在这里被拒。
bool outer_ring_is_white(const cv::Mat& binary, const cv::Mat& line_mask,
                         const cv::Mat* exemption, double cx, double cy, double width,
                         double height, double angle_deg, double scale, double min_white) {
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
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            if (line_mask.at<uint8_t>(y, x) != 0) {
                continue;
            }
            // 已提前检出的 ♯/♭/♮ 字形区域：白环统计豁免（不把紧贴符头的临时记号墨迹
            // 当成梁/黑块拒绝符头）。
            if (exemption != nullptr && !exemption->empty() &&
                exemption->at<uint8_t>(y, x) != 0) {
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
            if (binary.at<uchar>(y, x) == 0) {
                ++white;
            }
        }
    }
    if (total < 20) {
        return true;
    }
    return static_cast<double>(white) / static_cast<double>(total) >= min_white;
}
}  // namespace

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

// 谱线外实心符头的局部精定位：高音/低音延伸音常被光束或裁片边缘削弱 raw NCC，
// 在候选 ±6px 内找“模板椭圆内部实心墨≥0.80 且外圈白≥0.45”的位置；命中返回并把中心
// 修正到该位置（休止钩/梁端内部发白或外圈被填满，过不了双闸）。
bool refine_off_staff_solid_head(const cv::Mat& binary, const cv::Mat& line_mask,
                                 const HeadTemplate& templ, double deg, double cx0, double cy0,
                                 double* out_cx, double* out_cy, double* out_interior) {
    const double a_px = std::max(1.0, std::round(0.5 * templ.width_deg * deg));
    const double b_px = std::max(1.0, std::round(0.5 * templ.height_deg * deg));
    const int half_w = static_cast<int>(std::lround(a_px)) + 3;
    const int half_h = static_cast<int>(std::lround(b_px)) + 3;
    double best = 0.0;
    for (int dy = -6; dy <= 6; dy += 2) {
        for (int dx = -6; dx <= 6; dx += 2) {
            const int cx = static_cast<int>(std::lround(cx0)) + dx;
            const int cy = static_cast<int>(std::lround(cy0)) + dy;
            cv::Rect roi(cx - half_w, cy - half_h, 2 * half_w + 1, 2 * half_h + 1);
            roi &= cv::Rect(0, 0, binary.cols, binary.rows);
            if (roi.width < 5 || roi.height < 5) {
                continue;
            }
            cv::Mat mask = cv::Mat::zeros(roi.size(), CV_8U);
            cv::ellipse(mask, cv::Point(cx - roi.x, cy - roi.y),
                        cv::Size(std::max(1, static_cast<int>(std::lround(a_px))),
                                 std::max(1, static_cast<int>(std::lround(b_px)))),
                        templ.angle_deg, 0.0, 360.0, cv::Scalar(255), cv::FILLED);
            const int total = cv::countNonZero(mask);
            if (total < 20) {
                continue;
            }
            cv::Mat ink_inside;
            cv::bitwise_and(binary(roi), mask, ink_inside);
            const double interior = static_cast<double>(cv::countNonZero(ink_inside)) / total;
            if (interior < 0.80) {
                continue;
            }
            if (!outer_ring_is_white(binary, line_mask, nullptr, cx, cy, 2.0 * a_px, 2.0 * b_px,
                                     templ.angle_deg, 1.30, 0.45)) {
                continue;
            }
            if (interior > best) {
                best = interior;
                *out_cx = cx;
                *out_cy = cy;
                *out_interior = interior;
            }
        }
    }
    return best >= 0.80;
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
std::vector<RawNoteHead> find_template_noteheads(
    const cv::Mat& ink, const cv::Mat& binary, double deg,
    const std::vector<float>& staff_lines, const StaffSymbolOptions::NoteHeads& options,
    HeadScanStats* stats, HeadScanScratch* scratch, const cv::Mat* ring_exemption) {
    const std::vector<HeadTemplate>& templates =
        templates_for_deg(deg, options.compact_templates);
    const cv::Mat line_mask =
        ::aiaomr::measure::detail::staff::pure_staff_line_mask(binary, staff_lines);
    HeadScanScratch local_scratch;
    HeadScanScratch& masks = scratch != nullptr ? *scratch : local_scratch;
    const auto prefilter_started = std::chrono::steady_clock::now();

    // 只在有墨迹的内容 bbox 上做匹配；外侧按最大模板半宽扩一圈，避免贴边符头被裁掉。
    std::vector<cv::Point> content_points;
    cv::findNonZero(binary, content_points);
    if (content_points.empty()) {
        return {};
    }
    cv::Rect content = cv::boundingRect(content_points);
    int pad_x = 0;
    int pad_y = 0;
    for (const HeadTemplate& head_template : templates) {
        pad_x = std::max(pad_x, head_template.image.cols / 2 + 2);
        pad_y = std::max(pad_y, head_template.image.rows / 2 + 2);
    }
    content.x = std::max(0, content.x - pad_x);
    content.y = std::max(0, content.y - pad_y);
    content.width = std::min(ink.cols - content.x, content.width + 2 * pad_x);
    content.height = std::min(ink.rows - content.y, content.height + 2 * pad_y);
    if (content.empty()) {
        return {};
    }
    const cv::Mat ink_roi = ink(content);
    if (stats != nullptr) {
        stats->prefilter_ms += std::chrono::duration<double, std::milli>(
                                   std::chrono::steady_clock::now() - prefilter_started)
                                   .count();
    }

    struct Hit {
        float cx{0};
        float cy{0};
        float score{0};    // 验收分：实心=NCC，空心=coverage
        float ncc{0};      // 模板原始 NCC（两族同一量纲，用于候选排序/去重）
        float angle_deg{0};
        float template_width{0};   // 命中模板全轴长（deg）
        float template_height{0};
        bool hollow{false};
        bool rescued{false};
        int width{0};
        int height{0};
        float raw_ncc{0};
        float weighted_ncc{0};
    };
    std::vector<Hit> hits;
    const int window = std::max(3, static_cast<int>(std::lround(0.35 * deg)) | 1);
    constexpr double kNccMin = 0.35;
    double solid_ms = 0.0;
    double hollow_small_ms = 0.0;
    double hollow_large_ms = 0.0;
    // 响应/掩码缓冲按“最小模板 → 最大输出”一次分配，模板循环内只取 ROI 视图复用，
    // 避免 24 次 0.95 MB 的分配/释放（走 allocator 与首次触碰的缺页）。
    int min_template_w = ink_roi.cols;
    int min_template_h = ink_roi.rows;
    int max_template_w = 0;
    int max_template_h = 0;
    for (const HeadTemplate& head_template : templates) {
        min_template_w = std::min(min_template_w, head_template.image.cols);
        min_template_h = std::min(min_template_h, head_template.image.rows);
        max_template_w = std::max(max_template_w, head_template.image.cols);
        max_template_h = std::max(max_template_h, head_template.image.rows);
    }
    const int max_out_w = std::max(1, ink_roi.cols - min_template_w + 1);
    const int max_out_h = std::max(1, ink_roi.rows - min_template_h + 1);
    cv::Mat response_buf(max_out_h, max_out_w, CV_32F);
    cv::Mat mask_buf(max_out_h, max_out_w, CV_8U);
    // 候选复核的 ROI 缓冲：空心判定要 1.25 倍画布（补洞图/白区/椭圆内墨迹），
    // 按最大尺寸分配一次，逐候选只取子视图复用，避免每候选 4~5 次分配。
    const int max_exp_w = std::max(3, static_cast<int>(std::lround(max_template_w * 1.25)));
    const int max_exp_h = std::max(3, static_cast<int>(std::lround(max_template_h * 1.25)));
    cv::Mat filled_buf(max_exp_h, max_exp_w, CV_8U);
    cv::Mat white_buf(max_exp_h, max_exp_w, CV_8U);
    cv::Mat white_inside_buf(max_exp_h, max_exp_w, CV_8U);
    cv::Mat inside_ink_buf(max_exp_h, max_exp_w, CV_8U);
    std::vector<cv::Point> ink_points;
    ink_points.reserve(4096);
    std::vector<cv::Point> points;
    points.reserve(4096);
    const auto candidates_started = std::chrono::steady_clock::now();
    for (const HeadTemplate& head_template : templates) {
        if (head_template.image.rows >= ink_roi.rows ||
            head_template.image.cols >= ink_roi.cols) {
            continue;
        }
        const cv::Rect out_rect(0, 0, ink_roi.cols - head_template.image.cols + 1,
                                ink_roi.rows - head_template.image.rows + 1);
        const auto match_started = std::chrono::steady_clock::now();
        cv::Mat response = response_buf(out_rect);
        cv::matchTemplate(ink_roi, head_template.image, response, cv::TM_CCOEFF_NORMED);
        const double match_ms = std::chrono::duration<double, std::milli>(
                                    std::chrono::steady_clock::now() - match_started)
                                    .count();
        if (head_template.group == TemplateGroup::kSolid) {
            solid_ms += match_ms;
        } else if (head_template.group == TemplateGroup::kHollowSmall) {
            hollow_small_ms += match_ms;
        } else {
            hollow_large_ms += match_ms;
        }
        cv::Mat mask = mask_buf(out_rect);
        cv::threshold(response, mask, kNccMin, 255, cv::THRESH_BINARY);
        points.clear();
        cv::findNonZero(mask, points);
        if (stats != nullptr) {
            stats->thresholded += static_cast<int>(points.size());
        }
        const int half = window / 2;
        for (const cv::Point& point : points) {
            const int left = point.x + content.x;
            const int top = point.y + content.y;
            const cv::Rect patch_rect(left, top, head_template.image.cols,
                                      head_template.image.rows);
            if (patch_rect.x < 0 || patch_rect.y < 0 ||
                patch_rect.br().x > ink.cols || patch_rect.br().y > ink.rows) {
                continue;
            }
            // 稀疏局部极大：只对过阈值的点检查邻域，避免全图 dilate + 全像素扫描。
            const float score = response.at<float>(point);
            const int x0 = std::max(0, point.x - half);
            const int x1 = std::min(response.cols, point.x + half + 1);
            const int y0 = std::max(0, point.y - half);
            const int y1 = std::min(response.rows, point.y + half + 1);
            float local_max = -1e9f;
            for (int y = y0; y < y1; ++y) {
                const float* row = response.ptr<float>(y);
                for (int x = x0; x < x1; ++x) {
                    local_max = std::max(local_max, row[x]);
                }
            }
            if (score < local_max - 1e-6f) {
                continue;
            }
            if (stats != nullptr) {
                ++stats->local_max;
            }

            const cv::Mat patch = ink(patch_rect);
            const double ink_fraction = cv::mean(patch)[0];
            if (ink_fraction < 0.30 || ink_fraction > 0.88) {
                continue;
            }
            if (stats != nullptr) {
                ++stats->verified;
            }
            // 已确认（raw NCC 过本族硬门）的候选：记录其 WZNCC 作为同族相对门标定与诊断；
            // raw 通过时不做救援判定，行为与旧版一致（分数只进 RawNoteHead 诊断）。
            const bool raw_passed = head_template.hollow_family ? score >= kHollowNccMin
                                                                : score >= kSolidNccMin;
            double weighted_ncc = 0.0;
            if (raw_passed) {
                weighted_ncc = weighted_zncc_best(ink, head_template.image,
                                                  head_template.weight, line_mask, patch_rect,
                                                  kWzLineWeight);
                if (scratch != nullptr) {
                    scratch->confirmed_wz[static_cast<std::size_t>(head_template.group)]
                        .push_back(static_cast<float>(weighted_ncc));
                }
            }
            // 家族硬 NCC 门保留旧行为（清晰扫描/视频同判据）；只有 raw NCC 不过门时
            // 才用加权 ZNCC 复核（候选生成仍是低门 0.35，成本可控）。WZNCC 权重：墨 1.0、
            // 过渡 0.6、外环软带 0.2、更外围 0，谱线行再降权；能容忍附着符尾/连音弧/横梁的
            // 额外墨迹，又惩罚“外圈被填满”的黑块/梁端假阳。
            bool solid_rescue = false;
            bool hollow_rescue = false;
            bool off_staff_blob = false;
            double off_staff_cx = 0.0;
            double off_staff_cy = 0.0;
            if (head_template.hollow_family) {
                if (score < kHollowNccMin) {
                    if (head_template.group != TemplateGroup::kHollowSmall &&
                        head_template.group != TemplateGroup::kHollowLarge) {
                        continue;
                    }
                    if (score < kHollowGeometryRescueNccMin) {
                        continue;
                    }
                    weighted_ncc = weighted_zncc_best(ink, head_template.image,
                                                      head_template.weight, line_mask, patch_rect,
                                                      kWzLineWeight);
                    hollow_rescue = true;
                }
            } else if (score < kSolidNccMin) {
                weighted_ncc = weighted_zncc_best(ink, head_template.image,
                                                  head_template.weight, line_mask, patch_rect,
                                                  kWzLineWeight);
                const double wz_min = scratch != nullptr
                                          ? relative_wz_min(*scratch, head_template.group,
                                                            kSolidHeadWzMin)
                                          : kSolidHeadWzMin;
                const bool by_wzncc = weighted_ncc >= wz_min;
                const double interior =
                    solid_interior_ink_ratio(binary, patch_rect, head_template, deg);
                const bool by_interior =
                    score >= kSolidRescueNccMin && interior >= kSolidInteriorInkMin;
                // 合法谱线外符头（上方/下方延伸音）常被裁片边缘/光束削弱 raw NCC；这类候选
                // 只在“离谱外线 ≥0.75deg”的位置放宽，并且要求椭圆内部实心墨≥0.86（休止钩/
                // 梁端内部发白，过不了）。最终 off-staff 容差闸在 staff_symbols 里再验一次。
                const double patch_cy =
                    static_cast<double>(patch_rect.y) + patch_rect.height / 2.0;
                const bool off_staff_position =
                    patch_cy < static_cast<double>(staff_lines.front()) - 0.75 * deg ||
                    patch_cy > static_cast<double>(staff_lines.back()) + 0.75 * deg;
                const bool by_off_staff = off_staff_position && score >= 0.42 &&
                                          interior >= kOffStaffInteriorInkMin;
                bool by_off_staff_blob = false;
                if (off_staff_position && score >= 0.42) {
                    double blob_cx = 0.0;
                    double blob_cy = 0.0;
                    double blob_interior = 0.0;
                    const double patch_cx =
                        static_cast<double>(patch_rect.x) + patch_rect.width / 2.0;
                    if (refine_off_staff_solid_head(binary, line_mask, head_template, deg,
                                                    patch_cx, patch_cy, &blob_cx, &blob_cy,
                                                    &blob_interior)) {
                        by_off_staff_blob = true;
                        off_staff_blob = true;
                        off_staff_cx = blob_cx;
                        off_staff_cy = blob_cy;
                        weighted_ncc = blob_interior;
                    }
                }
                if (!by_wzncc && !by_interior && !by_off_staff && !by_off_staff_blob) {
                    continue;
                }
                solid_rescue = true;
            }
            (void)solid_rescue;
            int measured_width = head_template.image.cols;
            int measured_height = head_template.image.rows;
            double measured_cx =
                static_cast<double>(patch_rect.x) + head_template.image.cols / 2.0;
            double measured_cy =
                static_cast<double>(patch_rect.y) + head_template.image.rows / 2.0;
            // WZNCC/回退救援候选：用模板椭圆内的墨迹质心修正中心（附着符尾/连音弧会让
            // matchTemplate 峰值偏移 1–3px，附着墨迹会让中心偏离网格）。
            if (solid_rescue || hollow_rescue) {
                const double a_px = std::max(
                    1.0, static_cast<double>(std::lround(0.5 * head_template.width_deg * deg)));
                const double b_px = std::max(
                    1.0, static_cast<double>(std::lround(0.5 * head_template.height_deg * deg)));
                const cv::Mat& ellipse = cached_ellipse_mask(
                    masks, head_template.image.cols, head_template.image.rows,
                    head_template.image.cols / 2.0, head_template.image.rows / 2.0, a_px, b_px,
                    head_template.angle_deg);
                const cv::Mat patch = binary(patch_rect);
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
                    measured_cx = patch_rect.x + sum_x / count;
                    measured_cy = patch_rect.y + sum_y / count;
                }
            }
            if (off_staff_blob) {
                // 谱线外弱模板候选：中心用“椭圆内实心墨最佳位置”覆盖质心结果。
                measured_cx = off_staff_cx;
                measured_cy = off_staff_cy;
            }

            const cv::Mat patch_bin = binary(patch_rect);   // 只读：findContours 不改输入
            // 全/二分头：在“与模板椭圆同心、1.25 倍大小”的椭圆里找被黑色围住的白色区域
            // （模板椭圆常比实际墨环小，1.25 倍避免边界切进孔里）。
            double enclosed_area = 0.0;
            double ellipse_area = 1.0;
            HollowHoleStats hole_stats;
            double coverage = 0.0;
            if (head_template.hollow_family) {
                if (stats != nullptr) {
                    ++stats->hollow_checked;
                }
                const double a_px = std::max(
                    1.0, static_cast<double>(std::lround(0.5 * head_template.width_deg * deg)));
                const double b_px = std::max(
                    1.0, static_cast<double>(std::lround(0.5 * head_template.height_deg * deg)));
                ellipse_area = kPi * a_px * b_px;
                const int exp_w = std::max(
                    3, static_cast<int>(std::lround(head_template.image.cols * 1.25)));
                const int exp_h = std::max(
                    3, static_cast<int>(std::lround(head_template.image.rows * 1.25)));
                const int cx = patch_rect.x + head_template.image.cols / 2;
                const int cy = patch_rect.y + head_template.image.rows / 2;
                cv::Rect exp_rect(cx - exp_w / 2, cy - exp_h / 2, exp_w, exp_h);
                exp_rect &= cv::Rect(0, 0, binary.cols, binary.rows);
                if (exp_rect.width >= 3 && exp_rect.height >= 3) {
                    // 贴裁片边缘时 exp 区域会被裁小：椭圆中心按实际 patch 坐标换算。
                    const double ecx = static_cast<double>(cx - exp_rect.x);
                    const double ecy = static_cast<double>(cy - exp_rect.y);
                    const cv::Rect local_rect(0, 0, exp_rect.width, exp_rect.height);
                    const cv::Mat exp_bin = binary(exp_rect);
                    cv::Mat filled_patch = filled_buf(local_rect);
                    const cv::Mat& exp_mask = cached_ellipse_mask(
                        masks, exp_rect.width, exp_rect.height, ecx, ecy, 1.25 * a_px,
                        1.25 * b_px, head_template.angle_deg);
                    enclosed_area = enclosed_whites_in_ellipse(exp_bin, exp_mask, &filled_patch,
                                                               &hole_stats);
                    const cv::Mat& orig_mask = cached_ellipse_mask(
                        masks, exp_rect.width, exp_rect.height, ecx, ecy, a_px, b_px,
                        head_template.angle_deg);
                    // 覆盖率 = 1 − 填洞后原椭圆内剩余白 / 椭圆面积。
                    cv::Mat white_after = white_buf(local_rect);
                    cv::compare(filled_patch, 0, white_after, cv::CMP_EQ);
                    cv::Mat white_inside = white_inside_buf(local_rect);
                    cv::bitwise_and(white_after, orig_mask, white_inside);
                    coverage =
                        1.0 - static_cast<double>(cv::countNonZero(white_inside)) /
                                  std::max(1.0, static_cast<double>(
                                                    cv::countNonZero(orig_mask)));
                    // 实际头尺寸：填洞后椭圆内墨迹的外接框（模板尺寸常偏小）。
                    cv::Mat inside_ink = inside_ink_buf(local_rect);
                    cv::bitwise_and(filled_patch, orig_mask, inside_ink);
                    ink_points.clear();
                    cv::findNonZero(inside_ink, ink_points);
                    if (!ink_points.empty()) {
                        const cv::Rect ink_box = cv::boundingRect(ink_points);
                        measured_width = ink_box.width;
                        measured_height = ink_box.height;
                        measured_cx = exp_rect.x + ink_box.x + ink_box.width / 2.0;
                        measured_cy = exp_rect.y + ink_box.y + ink_box.height / 2.0;
                    }
                }
            }
            double accept_score = score;
            bool hollow = false;
            if (head_template.hollow_family) {
                const double hole_ratio = enclosed_area / std::max(1.0, ellipse_area);
                const bool narrow_family =
                    head_template.group == TemplateGroup::kHollowSmall;
                const double ratio_min =
                    narrow_family ? kHalfHoleRatioMin : kWholeHoleRatioMin;
                const double ratio_max =
                    narrow_family ? kHalfHoleRatioMax : kWholeHoleRatioMax;
                // 细/淡空心头的填洞覆盖率会略低于硬门（实测 0.78–0.80）；只在这个 0.02
                // 窄带里放宽，并要求主洞形状是干净的椭圆环（梁隙/旗湾形状不满足）。
                const bool shape_clean =
                    hole_stats.aspect <= kHollowShapeAspectMax &&
                    hole_stats.circularity >= kHollowShapeCircularityMin;
                const bool rescue =
                    coverage >= kHollowCoverageRescueMin && coverage < kHollowCoverageMin &&
                    shape_clean;
                if (coverage < kHollowCoverageMin && !rescue) {
                    continue;
                }
                if (hollow_rescue) {
                    // 真空心符头（全/二分）是横扁椭圆，实测墨环宽/高 1.6–2.1；十六分休止钩
                    // 围出的白隙近圆（宽/高≈0.9），必须在救援里排除（小字号休止钩假阳）。
                    const double measured_aspect =
                        measured_height > 0 ? static_cast<double>(measured_width) / measured_height
                                            : 0.0;
                    if (measured_aspect < kHollowRescueMinMeasuredAspect ||
                        measured_aspect > kHollowRescueMaxMeasuredAspect) {
                        continue;
                    }
                }
                const double hollow_wz_min =
                    scratch != nullptr ? relative_wz_min(*scratch, head_template.group,
                                                         kWholeNoteWzMin)
                                       : kWholeNoteWzMin;
                if (hollow_rescue && weighted_ncc < hollow_wz_min) {
                    // WZNCC 不足以单独放行时才要求几何闸；WZNCC 高（≥0.52）的环候选直接进入
                    // 洞比例/形状闸，覆盖“附着连音弧把 coverage 压低”的全音符。
                    if (coverage < kHollowLargeRescueCoverageMin ||
                        hole_stats.circularity < kHollowLargeRescueCircularityMin ||
                        hole_stats.centroid_offset > kHollowLargeRescueCentroidOffsetMax) {
                        continue;
                    }
                }
                if (hole_ratio < ratio_min || hole_ratio > ratio_max) {
                    continue;
                }
                // 梁间/梁端的白隙也是“被墨围住的白区”，但形状是细长条或碎边；真空心符头的
                // 主洞是近似椭圆的闭合环（实测 aspect<=2.4、circularity>=0.72）。
                if (hole_stats.aspect > kHollowMaxHoleAspect &&
                    hole_stats.circularity < kHollowMinHoleCircularity) {
                    continue;
                }
                accept_score = coverage;
                hollow = true;
            }
            // 负形：四分休止是细折线，墨迹填不满其凸包；实心符头应接近实心（空心没有这条）。
            if (!hollow) {
                std::vector<std::vector<cv::Point>> contours;
                cv::findContours(patch_bin, contours, cv::RETR_EXTERNAL,
                                 cv::CHAIN_APPROX_SIMPLE);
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
                if (best_solidity > 0.0 && best_solidity < 0.62) {
                    continue;
                }
            }
            // 已提前检出的 ♯/♭/♮ 字形框内不再出符头：♭ 的碗心也是“被墨围住的圆洞”，
            // 形状与细空心头几乎一样（fixture night_dancer 实测），靠形状分不开；
            // 但这些位置已经由 accidental_scan 占用，符头中心落进去必然是误检。
            if (ring_exemption != nullptr && !ring_exemption->empty()) {
                const int mx = std::clamp(static_cast<int>(std::lround(measured_cx)), 0,
                                          ring_exemption->cols - 1);
                const int my = std::clamp(static_cast<int>(std::lround(measured_cy)), 0,
                                          ring_exemption->rows - 1);
                if (ring_exemption->at<uint8_t>(my, mx) != 0) {
                    continue;
                }
            }
            // 救援候选（实心符头与符尾/连音弧粘连）外圈白环会被粘连笔迹占掉一部分，
            // 用更松的 0.30 下限；横梁交汇/黑块仍会在更低的白比例上被拒。
            const double ring_white_min = (solid_rescue || hollow_rescue)
                                              ? kSolidRescueRingWhiteMin
                                              : options.outer_ring_white_min;
            if (!outer_ring_is_white(binary, line_mask, ring_exemption, measured_cx,
                                     measured_cy, measured_width, measured_height,
                                     head_template.angle_deg, options.outer_ring_scale,
                                     ring_white_min)) {
                continue;
            }
            hits.push_back(Hit{static_cast<float>(measured_cx),
                               static_cast<float>(measured_cy),
                               static_cast<float>(accept_score),
                               static_cast<float>(score), head_template.angle_deg,
                               head_template.width_deg, head_template.height_deg, hollow,
                               solid_rescue || hollow_rescue, measured_width, measured_height,
                               static_cast<float>(score), static_cast<float>(weighted_ncc)});
        }
    }
    // 候选排序用同一量纲的模板 NCC：实心验收分是 NCC、空心是 coverage，
    // 若混用再给空心加 bonus，弱空心候选会压过真实实心头。
    std::sort(hits.begin(), hits.end(), [](const Hit& left, const Hit& right) {
        if (left.ncc != right.ncc) {
            return left.ncc > right.ncc;
        }
        return left.score > right.score;
    });
    std::vector<RawNoteHead> raw;
    const double dedup = 0.5 * deg;
    for (const Hit& hit : hits) {
        bool duplicate = false;
        for (const RawNoteHead& existing : raw) {
            if (std::abs(existing.cx - hit.cx) <= dedup &&
                std::abs(existing.cy - hit.cy) <= dedup) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        RawNoteHead head;
        head.box = common::Rect{static_cast<int>(std::lround(hit.cx - hit.width / 2.0)),
                                static_cast<int>(std::lround(hit.cy - hit.height / 2.0)),
                                hit.width, hit.height};
        head.cx = hit.cx;
        head.cy = hit.cy;
        head.width_deg = hit.width / deg;
        head.height_deg = hit.height / deg;
        head.angle_deg = hit.angle_deg;
        head.template_width_deg = hit.template_width;
        head.template_height_deg = hit.template_height;
        head.aspect = std::max(head.width_deg, head.height_deg) /
                      std::min(head.width_deg, head.height_deg);
        head.fill_kind = hit.hollow ? NoteHeadFill::kHollow : NoteHeadFill::kFilled;
        head.raw_ncc = hit.raw_ncc;
        head.weighted_ncc = hit.weighted_ncc;
        head.rescued = hit.rescued;
        head.circularity = hit.score;
        raw.push_back(head);
    }
    if (stats != nullptr) {
        stats->solid_ms += solid_ms;
        stats->hollow_small_ms += hollow_small_ms;
        stats->hollow_large_ms += hollow_large_ms;
        const double loop_ms = std::chrono::duration<double, std::milli>(
                                   std::chrono::steady_clock::now() - candidates_started)
                                   .count();
        stats->candidates_ms +=
            std::max(0.0, loop_ms - (solid_ms + hollow_small_ms + hollow_large_ms));
    }

    return raw;
}

}  // namespace aiaomr::measure::detail::headscan
