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
// 粘连/低清救援：符头与符尾/连音弧/横梁粘在一起时模板 NCC 会掉到 0.58–0.72
// （da_shi cell18 实心 16 分音符 0.617、cell96 整行 ~0.71 被 0.72 硬门整行拒收）。
// 救援不单纯降 NCC：实心要求模板椭圆内部实心墨 ≥0.85；空心只救全音符环（kHollowLarge），
// 且洞长宽比须接近模板（约 2:1）。半空心头/休止符弯钩不救援（避免把休止符救成符头）。
constexpr double kSolidRescueNccMin = 0.58;
constexpr double kSolidInteriorInkMin = 0.85;
constexpr double kSolidRescueRingWhiteMin = 0.30;
constexpr double kHollowLargeRescueNccMin = 0.40;
constexpr double kHollowLargeRescueCoverageMin = 0.82;
constexpr double kHollowLargeRescueCircularityMin = 0.75;
constexpr double kHollowLargeRescueCentroidOffsetMax = 1.3;

// 实心符头救援：模板椭圆内部应几乎全是墨。符尾/连音弧/横梁粘连只增加椭圆外的墨迹，
// 不会把椭圆内部变空；空心头内部是白，因此不会被误判成实心。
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

std::vector<RawNoteHead> find_template_noteheads(
    const cv::Mat& ink, const cv::Mat& binary, double deg,
    const std::vector<float>& staff_lines, const StaffSymbolOptions::NoteHeads& options,
    HeadScanStats* stats, HeadScanScratch* scratch, const cv::Mat* ring_exemption) {
    const std::vector<HeadTemplate>& templates = templates_for_deg(deg);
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
        int width{0};
        int height{0};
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
            // 家族各自的门：实心族用实心椭圆 NCC；空心族用椭圆环 NCC（2026-11-26 起
            // 空心模板是环，不再借实心模板，故两族独立判定、不再互相跳过）。
            // 实心族第二道救援：视频/低清页里实心符头与符尾/连音弧/横梁粘连时 NCC 会掉到
            // 0.58–0.72（da_shi cell18 0.617、cell96 整行 0.71 被旧 0.72 闸拒收）。
            // 用“模板椭圆内部实心墨占比”几何复核兜底，不单纯降 NCC；空心头/休止折线内部
            // 是白/空，不满足该闸，所以不会被误救。
            // 空心族只救全音符环（da_shi cell25/52/53 全音符 NCC 0.40–0.50），且几何复核更严。
            bool solid_rescue = false;
            bool hollow_rescue = false;
            if (head_template.hollow_family) {
                if (score < kHollowNccMin) {
                    if (head_template.group != TemplateGroup::kHollowLarge ||
                        score < kHollowLargeRescueNccMin) {
                        continue;
                    }
                    hollow_rescue = true;
                }
            } else if (score < kSolidNccMin) {
                const double interior =
                    solid_interior_ink_ratio(binary, patch_rect, head_template, deg);
                if (score < kSolidRescueNccMin || interior < kSolidInteriorInkMin) {
                    continue;
                }
                solid_rescue = true;
            }
            (void)solid_rescue;
            const cv::Mat patch_bin = binary(patch_rect);   // 只读：findContours 不改输入
            // 全/二分头：在“与模板椭圆同心、1.25 倍大小”的椭圆里找被黑色围住的白色区域
            // （模板椭圆常比实际墨环小，1.25 倍避免边界切进孔里）。
            double enclosed_area = 0.0;
            double ellipse_area = 1.0;
            HollowHoleStats hole_stats;
            double coverage = 0.0;
            int measured_width = head_template.image.cols;
            int measured_height = head_template.image.rows;
            double measured_cx =
                static_cast<double>(patch_rect.x) + head_template.image.cols / 2.0;
            double measured_cy =
                static_cast<double>(patch_rect.y) + head_template.image.rows / 2.0;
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
                    // 全音符（semibreve）在粗体/低清页里的环洞接近圆、coverage 0.82–0.95、
                    // 洞圆度 0.75+、洞质心离环心 <1.3px；横梁/休止钩的白隙圆度/偏移都更差。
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
                               measured_width, measured_height});
        }
    }
    // 候选排序用同一量纲的模板 NCC：实心验收分是 NCC、空心是 coverage，
    // 若混用再给空心加 bonus，弱空心候选会压过真实实心头（m63/hanabi cell40 的根因）。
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
