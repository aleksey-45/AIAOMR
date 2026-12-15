#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail::headscan {

// B6：rule_id 稳定（只观测，不改判定）。
constexpr const char* kRuleHollowCoverageNarrow = "head.rescue.hollow_coverage_narrow";
constexpr const char* kRuleHollowAspect = "head.rescue.hollow_aspect";
constexpr const char* kRuleWholeNoteGeometry = "head.rescue.whole_note_geometry";
constexpr const char* kRuleHollowWzncc = "head.rescue.hollow_wzncc";
constexpr const char* kRuleHollowGeometryFallback = "head.rescue.hollow_geometry_fallback";

// 空心头：在“与模板椭圆同心、1.25 倍大小”的椭圆里找被黑色围住的白色区域，
// 统计洞面积/覆盖率，并用填洞后椭圆内墨迹外接框修正实际头尺寸。
void measure_hollow_geometry(const CandidateContext& context, const HeadTemplate& head_template,
                             const cv::Rect& patch_rect, CandidateEval& eval) {
    if (context.stats != nullptr) {
        ++context.stats->hollow_checked;
    }
    const double a_px = std::max(
        1.0, static_cast<double>(std::lround(0.5 * head_template.width_deg * context.deg)));
    const double b_px = std::max(
        1.0, static_cast<double>(std::lround(0.5 * head_template.height_deg * context.deg)));
    eval.ellipse_area = kPi * a_px * b_px;
    const int exp_w = std::max(3, static_cast<int>(std::lround(head_template.image.cols * 1.25)));
    const int exp_h = std::max(3, static_cast<int>(std::lround(head_template.image.rows * 1.25)));
    const int cx = patch_rect.x + head_template.image.cols / 2;
    const int cy = patch_rect.y + head_template.image.rows / 2;
    cv::Rect exp_rect(cx - exp_w / 2, cy - exp_h / 2, exp_w, exp_h);
    exp_rect &= cv::Rect(0, 0, context.binary.cols, context.binary.rows);
    if (exp_rect.width >= 3 && exp_rect.height >= 3) {
        // 贴裁片边缘时 exp 区域会被裁小：椭圆中心按实际 patch 坐标换算。
        const double ecx = static_cast<double>(cx - exp_rect.x);
        const double ecy = static_cast<double>(cy - exp_rect.y);
        const cv::Rect local_rect(0, 0, exp_rect.width, exp_rect.height);
        const cv::Mat exp_bin = context.binary(exp_rect);
        cv::Mat filled_patch = context.filled_buf(local_rect);
        const cv::Mat& exp_mask =
            cached_ellipse_mask(context.masks, exp_rect.width, exp_rect.height, ecx, ecy,
                                1.25 * a_px, 1.25 * b_px, head_template.angle_deg);
        eval.enclosed_area =
            enclosed_whites_in_ellipse(exp_bin, exp_mask, &filled_patch, &eval.hole_stats);
        const cv::Mat& orig_mask =
            cached_ellipse_mask(context.masks, exp_rect.width, exp_rect.height, ecx, ecy, a_px,
                                b_px, head_template.angle_deg);
        // 覆盖率 = 1 − 填洞后原椭圆内剩余白 / 椭圆面积。
        cv::Mat white_after = context.white_buf(local_rect);
        cv::compare(filled_patch, 0, white_after, cv::CMP_EQ);
        cv::Mat white_inside = context.white_inside_buf(local_rect);
        cv::bitwise_and(white_after, orig_mask, white_inside);
        eval.coverage = 1.0 - static_cast<double>(cv::countNonZero(white_inside)) /
                                  std::max(1.0, static_cast<double>(cv::countNonZero(orig_mask)));
        // 实际头尺寸：填洞后椭圆内墨迹的外接框（模板尺寸常偏小）。
        cv::Mat inside_ink = context.inside_ink_buf(local_rect);
        cv::bitwise_and(filled_patch, orig_mask, inside_ink);
        context.ink_points.clear();
        cv::findNonZero(inside_ink, context.ink_points);
        if (!context.ink_points.empty()) {
            const cv::Rect ink_box = cv::boundingRect(context.ink_points);
            eval.measured_width = ink_box.width;
            eval.measured_height = ink_box.height;
            eval.measured_cx = exp_rect.x + ink_box.x + ink_box.width / 2.0;
            eval.measured_cy = exp_rect.y + ink_box.y + ink_box.height / 2.0;
        }
    }
}

// 视频全音符环的几何兜底：只用于 HollowLarge，要求填洞率、洞比例、实测宽高比、
// 洞圆度和相对洞心偏移同时成立。模板 NCC 因连音弧/低清略低时仍能收，不靠降低族 NCC 门。
bool whole_note_geometry_ok(const CandidateEval& eval, TemplateGroup group) {
    if (group != TemplateGroup::kHollowLarge) {
        return false;
    }
    const double hole_ratio = eval.enclosed_area / std::max(1.0, eval.ellipse_area);
    const double measured_aspect =
        eval.measured_height > 0 ? static_cast<double>(eval.measured_width) / eval.measured_height
                                 : 0.0;
    return measured_aspect >= kHollowRescueMinMeasuredAspect &&
           measured_aspect <= kHollowRescueMaxMeasuredAspect &&
           eval.coverage >= kWholeNoteGeometryMinCoverage &&
           hole_ratio >= kWholeNoteGeometryMinHoleRatio &&
           eval.hole_stats.aspect <= kHollowMaxHoleAspect &&
           eval.hole_stats.circularity >= kWholeNoteGeometryMinCircularity &&
           eval.hole_stats.centroid_offset <=
               std::max(kHollowLargeRescueCentroidOffsetMax,
                        kWholeNoteGeometryMaxCentroidFraction * eval.measured_width);
}

// 空心验收：填洞覆盖率硬门（+0.02 窄带形状救援）、救援候选的实测长宽比、
// 族内相对 WZNCC 门、洞面积比例与洞形状闸。每条 rescue 规则写 trace（只观测）。
bool accept_hollow_candidate(const CandidateContext& context, const HeadTemplate& head_template,
                             const cv::Rect& patch_rect, CandidateEval& eval) {
    const std::string_view target = target_name(head_template.group);
    // enclosed_area 是“最多两个被墨围住白洞”的面积和；斜线/符干把洞切成两块时两半都计入，
    // 不能只取最大洞。
    const double hole_ratio = eval.enclosed_area / std::max(1.0, eval.ellipse_area);
    const bool narrow_family = head_template.group == TemplateGroup::kHollowSmall;
    const double ratio_min = narrow_family ? kHalfHoleRatioMin : kWholeHoleRatioMin;
    const double ratio_max = narrow_family ? kHalfHoleRatioMax : kWholeHoleRatioMax;
    // 细/淡空心头的填洞覆盖率会略低于硬门（实测 0.78–0.80）；只在这个 0.02
    // 窄带里放宽，并要求主洞形状是干净的椭圆环（梁隙/旗湾形状不满足）。
    const bool shape_clean = eval.hole_stats.aspect <= kHollowShapeAspectMax &&
                             eval.hole_stats.circularity >= kHollowShapeCircularityMin;
    const bool rescue = eval.coverage >= kHollowCoverageRescueMin &&
                        eval.coverage < kHollowCoverageMin && shape_clean;
    if (eval.coverage < kHollowCoverageMin) {
        record_trace(context, kRuleHollowCoverageNarrow,
                     "hollow fill coverage in [0.78, 0.80) with clean ring hole shape", target,
                     "fill_coverage+hole_shape", "coverage_narrow", eval.coverage,
                     kHollowCoverageRescueMin, rescue,
                     rescue                                     ? "narrow_coverage_rescue_passed"
                     : eval.coverage < kHollowCoverageRescueMin ? "coverage_below_rescue_min"
                                                                : "hole_shape_not_clean",
                     patch_rect);
    }
    if (eval.coverage < kHollowCoverageMin && !rescue) {
        return false;
    }
    bool whole_note_geometry = false;
    if (eval.hollow_rescue) {
        // 真空心符头（全/二分）是横扁椭圆，实测墨环宽/高 1.6–2.1；十六分休止钩
        // 围出的白隙近圆（宽/高≈0.9），必须在救援里排除（小字号休止钩假阳）。
        const double measured_aspect =
            eval.measured_height > 0
                ? static_cast<double>(eval.measured_width) / eval.measured_height
                : 0.0;
        // 视频全音符：附着连音弧/低清会让模板峰值偏移，洞心相对模板中心可偏到 0.1 个
        // 头宽；但环的几何仍完整。对 HollowLarge 单独用几何兜底，不改空心族 NCC 门。
        whole_note_geometry = whole_note_geometry_ok(eval, head_template.group);
        if (head_template.group == TemplateGroup::kHollowLarge) {
            record_trace(context, kRuleWholeNoteGeometry,
                         "HollowLarge ring geometry fallback "
                         "(coverage/hole/aspect/shape/centroid)",
                         target, "ring_geometry(coverage,hole_ratio,aspect,circularity,centroid)",
                         "whole_note_geometry", eval.coverage, kWholeNoteGeometryMinCoverage,
                         whole_note_geometry,
                         whole_note_geometry ? "whole_note_geometry_passed"
                                             : "whole_note_geometry_failed",
                         patch_rect);
        }
        const bool aspect_ok = measured_aspect >= kHollowRescueMinMeasuredAspect &&
                               measured_aspect <= kHollowRescueMaxMeasuredAspect;
        record_trace(context, kRuleHollowAspect,
                     "hollow rescue: measured aspect within range (or whole-note geometry)", target,
                     "measured_aspect", "aspect_gate", measured_aspect,
                     kHollowRescueMinMeasuredAspect, whole_note_geometry || aspect_ok,
                     whole_note_geometry ? "whole_note_geometry_override"
                     : aspect_ok         ? "measured_aspect_passed"
                                         : "measured_aspect_out_of_range",
                     patch_rect);
        if (!whole_note_geometry && !aspect_ok) {
            return false;
        }
    }
    const double hollow_wz_min =
        context.scratch != nullptr
            ? relative_wz_min(*context.scratch, head_template.group, kWholeNoteWzMin)
            : kWholeNoteWzMin;
    if (!whole_note_geometry && eval.hollow_rescue) {
        const bool by_wzncc = eval.weighted_ncc >= hollow_wz_min;
        record_trace(context, kRuleHollowWzncc,
                     "hollow rescue: weighted ZNCC >= threshold (else geometry fallback)", target,
                     "weighted_zncc", "wzncc", eval.weighted_ncc, hollow_wz_min, by_wzncc,
                     by_wzncc ? "hollow_wzncc_passed" : "hollow_wzncc_below_threshold", patch_rect);
        // WZNCC 不足以单独放行时才要求几何闸；WZNCC 高（≥0.52）的环候选直接进入
        // 洞比例/形状闸，覆盖“附着连音弧把 coverage 压低”的全音符。
        if (!by_wzncc) {
            const bool geometry_ok =
                eval.coverage >= kHollowLargeRescueCoverageMin &&
                eval.hole_stats.circularity >= kHollowLargeRescueCircularityMin &&
                eval.hole_stats.centroid_offset <= kHollowLargeRescueCentroidOffsetMax;
            record_trace(context, kRuleHollowGeometryFallback,
                         "hollow rescue fallback: coverage/circularity/centroid clean ring", target,
                         "coverage+hole_circularity+centroid_offset", "hollow_geometry",
                         eval.coverage, kHollowLargeRescueCoverageMin, geometry_ok,
                         geometry_ok ? "hollow_geometry_fallback_passed"
                                     : "hollow_geometry_fallback_failed",
                         patch_rect);
            if (!geometry_ok) {
                return false;
            }
        }
    }
    if (hole_ratio < ratio_min || hole_ratio > ratio_max) {
        return false;
    }
    // 梁间/梁端的白隙也是“被墨围住的白区”，但形状是细长条或碎边；真空心符头的
    // 主洞是近似椭圆的闭合环（实测 aspect<=2.4、circularity>=0.72）。
    if (eval.hole_stats.aspect > kHollowMaxHoleAspect &&
        eval.hole_stats.circularity < kHollowMinHoleCircularity) {
        return false;
    }
    eval.accept_score = eval.coverage;
    eval.hollow = true;
    return true;
}

} // namespace aiaomr::measure::detail::headscan
