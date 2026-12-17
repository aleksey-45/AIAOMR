#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "rest_decision.hpp"
#include "rest_template_data.inc"
#include "../../internal/rescue_ablation.hpp"
#include "../../internal/rest_glyph.hpp"
#include "../../internal/template_match.hpp"
#include "../rest_internal.hpp"
#include "../staff_common.hpp"

// measure/staff：休止符模板路径。模板是“纯谱线像素已擦、字形跨线厚笔保留”的真实字形；
// 目标用原始二值（不擦谱线），1px 容差内做形状评分。四分/八分只由这里产出，
// 形态学钩族（四/八/十六分）已在 rests.cpp 删除。

namespace aiaomr::measure::detail::rest {

const RestGlyphTemplate& eighth_rest_glyph() {
    static const RestGlyphTemplate kTemplate{kEighthW, kEighthH, kEighthRows};
    return kTemplate;
}

namespace {

StaffRest make_rest(RestKind kind, const templ::TemplateScore& hit, const cv::Mat& image,
                    const std::vector<float>& lines, double confidence) {
    StaffRest rest;
    rest.kind = kind;
    rest.box = common::Rect{hit.x, hit.y, hit.w, hit.h};
    rest.x_ratio = image.cols > 0 ? static_cast<float>((hit.x + hit.w / 2.0) / image.cols) : 0.0f;
    rest.line_index = nearest_line_index(hit.y + hit.h / 2.0, lines);
    rest.confidence = confidence;
    return rest;
}

// 16/32：八分模板的脚贴 lowest_line（十六/三十二分的最底钩），再沿斜干向上
// 数“额外钩”（贴着上一根谱线、x 略右移）。2 钩=十六分，3 钩=三十二分。
std::vector<TemplatedRest> find_multi_rests(const cv::Mat& binary,
                                            const std::vector<std::vector<uint8_t>>& eighth,
                                            const std::vector<float>& lines, double deg,
                                            std::vector<DecisionTrace>* trace, int cell) {
    std::vector<TemplatedRest> out;
    if (lines.size() < 5 || eighth.empty() || eighth.front().empty()) {
        return out;
    }
    const int eighth_h = static_cast<int>(eighth.size());
    const int reach = std::max(4, static_cast<int>(std::lround(0.6 * deg)));
    const int lowest = static_cast<int>(std::lround(lines.back()));
    const bool hook_gate_off = ablation::disabled_by_token("rest.template.extra_hook_gate");
    for (const templ::TemplateScore& hit : templ::scan_line(binary, eighth, lowest, false, true)) {
        std::vector<common::Rect> extra;
        std::vector<int> trace_indexes;
        int top_y = hit.y;
        int left = hit.x;
        int right = hit.x + hit.w;
        int prev_x = hit.x;
        for (int step = 1; step <= 2; ++step) {
            const std::size_t line_index = lines.size() - 1 - static_cast<std::size_t>(step);
            const int anchor = static_cast<int>(std::lround(lines[line_index]));
            const int hook_y = anchor - (eighth_h - 1);
            templ::TemplateScore best;
            bool found = false;
            for (int x = prev_x - reach; x <= prev_x + reach; ++x) {
                const templ::TemplateScore score = templ::score_at(binary, eighth, x, hook_y);
                if (score.h <= 0) {
                    continue;
                }
                if (!found || score.score > best.score) {
                    best = score;
                    found = true;
                }
            }
            if (!found) {
                break;
            }
            // 16/32 额外钩门（保留规则）：通过/失败都记 trace；失败是负样例（accepted 恒 false）。
            const bool hook_passed = !hook_gate_off && templ::accepts_hook(best);
            if (trace != nullptr) {
                const common::Rect hook_box{best.x, best.y, best.w, best.h};
                trace->push_back(rest_trace(
                    RestRule::kExtraHookGate, best.score, hook_passed, false,
                    hook_gate_off
                        ? "ablation_disabled"
                        : (hook_passed ? "extra_hook_gate_passed" : "extra_hook_gate_failed"),
                    cell, &hook_box));
                if (hook_passed) {
                    trace_indexes.push_back(static_cast<int>(trace->size()) - 1);
                }
            }
            if (!hook_passed) {
                break;
            }
            extra.push_back(common::Rect{best.x, best.y, best.w, best.h});
            top_y = std::min(top_y, best.y);
            left = std::min(left, best.x);
            right = std::max(right, best.x + best.w);
            prev_x = best.x;
        }
        if (extra.empty()) {
            continue; // 只有底钩、没有额外钩：不是 16/32
        }
        TemplatedRest item;
        item.trace_indexes = std::move(trace_indexes);
        item.rest.kind = extra.size() == 1 ? RestKind::kSixteenth : RestKind::kThirtySecond;
        const int bottom = hit.y + hit.h - 1;
        item.rest.box = common::Rect{left, top_y, right - left, bottom - top_y + 1};
        item.rest.x_ratio =
            binary.cols > 0 ? static_cast<float>((left + right) / 2.0 / binary.cols) : 0.0f;
        item.rest.line_index = nearest_line_index(static_cast<double>(lowest), lines);
        item.rest.confidence = hit.score;
        item.rest.hook_boxes = std::move(extra);
        out.push_back(std::move(item));
    }
    return out;
}

} // namespace

std::vector<TemplatedRest> match_rest_templates(const skeleton::MeasureInput& crop,
                                                const StaffSymbols* symbols,
                                                std::vector<DecisionTrace>* trace) {
    std::vector<TemplatedRest> rests;
    if (crop.image.empty() || crop.deg <= 0.0f || crop.staff_lines.size() < 5) {
        return rests;
    }
    cv::Mat gray = staff::to_gray(crop.image);
    // 用 hysteresis 二值：Otsu 只给强墨，与强墨连通的弱墨（抗锯齿/视频边缘）补回来；
    // 否则 hanabi 这类视频帧的休止字形会被削掉一圈，模板覆盖率掉到 0.7 左右。
    cv::Mat binary = staff::binary_ink_hysteresis(gray, 0.4);
    // 匹配时保留谱线：模板是“纯谱线像素已擦除”的版本，目标里的谱线只会作为少量
    // 额外墨迹降低 precision（每格 2–3 行 × 模板宽），不改变形状判据；
    // 因此不需要在目标侧抹谱线，避免把跨线字形切坏。
    if (symbols != nullptr) {
        const auto clear = [&binary](const common::Rect& box) {
            const cv::Rect roi = cv::Rect(box.x, box.y, box.width, box.height) &
                                 cv::Rect(0, 0, binary.cols, binary.rows);
            if (!roi.empty()) {
                binary(roi).setTo(0);
            }
        };
        for (const NoteHead& head : symbols->noteheads) {
            clear(head.box);
        }
        for (const Stem& stem : symbols->stems) {
            clear(stem.box);
        }
        for (const BeamMark& beam : symbols->beams) {
            const int min_x = static_cast<int>(std::lround(
                std::min({beam.quad[0].x, beam.quad[1].x, beam.quad[2].x, beam.quad[3].x})));
            const int max_x = static_cast<int>(std::lround(
                std::max({beam.quad[0].x, beam.quad[1].x, beam.quad[2].x, beam.quad[3].x})));
            const int min_y = static_cast<int>(std::lround(
                std::min({beam.quad[0].y, beam.quad[1].y, beam.quad[2].y, beam.quad[3].y})));
            const int max_y = static_cast<int>(std::lround(
                std::max({beam.quad[0].y, beam.quad[1].y, beam.quad[2].y, beam.quad[3].y})));
            clear(common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1});
        }
    }
    const double scale = static_cast<double>(crop.deg) / 17.0;
    const int quarter_w = std::max(3, static_cast<int>(std::lround(kQuarterW * scale)));
    const int quarter_h = std::max(3, static_cast<int>(std::lround(kQuarterH * scale)));
    const int eighth_w = std::max(3, static_cast<int>(std::lround(kEighthW * scale)));
    const int eighth_h = std::max(3, static_cast<int>(std::lround(kEighthH * scale)));
    const auto quarter =
        templ::resample_template(kQuarterRows, kQuarterW, kQuarterH, quarter_w, quarter_h);
    const auto eighth =
        templ::resample_template(kEighthRows, kEighthW, kEighthH, eighth_w, eighth_h);
    const std::vector<float>& lines = crop.staff_lines;
    const int middle = static_cast<int>(std::lround(lines[lines.size() / 2]));
    const int second_lowest = static_cast<int>(std::lround(lines[lines.size() - 2]));
    // 先认 16/32 的整组钩，再扫第二低线的八分：16/32 的“上钩”形状和八分一样，
    // 若先扫第二低线会把它当八分；这里用整组 bbox 抑制这类同字形重复。
    std::vector<TemplatedRest> multi =
        find_multi_rests(binary, eighth, lines, crop.deg, trace, crop.index);
    std::vector<common::Rect> multi_boxes;
    multi_boxes.reserve(multi.size());
    for (const TemplatedRest& item : multi) {
        multi_boxes.push_back(item.rest.box);
    }
    for (const templ::TemplateScore& hit : templ::scan_line(binary, quarter, middle, true, false)) {
        const common::Rect box{hit.x, hit.y, hit.w, hit.h};
        if (template_suppressed_by_multi_group(box, multi_boxes)) {
            continue;
        }
        TemplatedRest item;
        item.rest = make_rest(RestKind::kQuarter, hit, binary, lines, hit.score);
        rests.push_back(std::move(item));
    }
    for (const templ::TemplateScore& hit :
         templ::scan_line(binary, eighth, second_lowest, false, false)) {
        const common::Rect box{hit.x, hit.y, hit.w, hit.h};
        if (template_suppressed_by_multi_group(box, multi_boxes)) {
            continue;
        }
        TemplatedRest item;
        item.rest = make_rest(RestKind::kEighth, hit, binary, lines, hit.score);
        rests.push_back(std::move(item));
    }
    for (TemplatedRest& item : multi) {
        rests.push_back(std::move(item));
    }
    std::sort(rests.begin(), rests.end(),
              [](const TemplatedRest& left, const TemplatedRest& right) {
                  if (left.rest.box.x != right.rest.box.x) {
                      return left.rest.box.x < right.rest.box.x;
                  }
                  return left.rest.box.y < right.rest.box.y;
              });
    return rests;
}

void merge_template_rests(std::vector<StaffRest>& rests, const skeleton::MeasureInput& crop,
                          const StaffSymbols* symbols, std::vector<DecisionTrace>* trace) {
    std::vector<DecisionTrace> local_trace;
    std::vector<DecisionTrace>* sink = trace != nullptr ? trace : &local_trace;
    const std::vector<TemplatedRest> templated = match_rest_templates(crop, symbols, sink);
    for (const TemplatedRest& hit : templated) {
        // 模板合并 guard（同位置同类型替换 / 异类型重叠阻断）在 rest decision 中判定。
        const TemplateMergeDecision decision = evaluate_template_merge(hit.rest, rests);
        for (auto it = decision.replace.rbegin(); it != decision.replace.rend(); ++it) {
            rests.erase(rests.begin() + static_cast<std::ptrdiff_t>(*it));
        }
        if (decision.keep) {
            // B6：归属该模板休止的 rescue/hook trace 随最终并入回填 accepted。
            for (const int index : hit.trace_indexes) {
                if (index >= 0 && static_cast<std::size_t>(index) < sink->size()) {
                    (*sink)[index].accepted = true;
                }
            }
            rests.push_back(hit.rest);
        }
    }
}

} // namespace aiaomr::measure::detail::rest
