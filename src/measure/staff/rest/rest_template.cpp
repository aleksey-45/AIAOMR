#include "rest_template.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include <opencv2/core.hpp>

#include "rest_template_data.inc"
#include "rest_template_match.hpp"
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

int nearest_line_index(double y, const std::vector<float>& lines) {
    int best = -1;
    double best_distance = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const double distance = std::abs(y - static_cast<double>(lines[i]));
        if (distance < best_distance) {
            best_distance = distance;
            best = static_cast<int>(i);
        }
    }
    return best;
}

StaffRest make_rest(RestKind kind, const TemplateScore& hit, const cv::Mat& image,
                    const std::vector<float>& lines, double confidence) {
    StaffRest rest;
    rest.kind = kind;
    rest.box = common::Rect{hit.x, hit.y, hit.w, hit.h};
    rest.x_ratio = image.cols > 0
                       ? static_cast<float>((hit.x + hit.w / 2.0) / image.cols)
                       : 0.0f;
    rest.line_index = nearest_line_index(hit.y + hit.h / 2.0, lines);
    rest.confidence = confidence;
    return rest;
}

struct MultiRest {
    StaffRest rest;
    std::vector<common::Rect> extra_hooks;
};

// 16/32：八分模板的脚贴 lowest_line（十六/三十二分的最底钩），再沿斜干向上
// 数“额外钩”（贴着上一根谱线、x 略右移）。2 钩=十六分，3 钩=三十二分。
std::vector<MultiRest> find_multi_rests(const cv::Mat& binary,
                                        const std::vector<std::vector<uint8_t>>& eighth,
                                        const std::vector<float>& lines, double deg) {
    std::vector<MultiRest> out;
    if (lines.size() < 5 || eighth.empty() || eighth.front().empty()) {
        return out;
    }
    const int eighth_h = static_cast<int>(eighth.size());
    const int reach = std::max(4, static_cast<int>(std::lround(0.6 * deg)));
    const int lowest = static_cast<int>(std::lround(lines.back()));
    for (const TemplateScore& hit : scan_line(binary, eighth, lowest, false, true)) {
        std::vector<common::Rect> extra;
        int top_y = hit.y;
        int left = hit.x;
        int right = hit.x + hit.w;
        int prev_x = hit.x;
        for (int step = 1; step <= 2; ++step) {
            const std::size_t line_index = lines.size() - 1 - static_cast<std::size_t>(step);
            const int anchor = static_cast<int>(std::lround(lines[line_index]));
            const int hook_y = anchor - (eighth_h - 1);
            TemplateScore best;
            bool found = false;
            for (int x = prev_x - reach; x <= prev_x + reach; ++x) {
                const TemplateScore score = score_at(binary, eighth, x, hook_y);
                if (score.h <= 0) {
                    continue;
                }
                if (!found || score.score > best.score) {
                    best = score;
                    found = true;
                }
            }
            if (!found || !accepts_hook(best)) {
                break;
            }
            extra.push_back(common::Rect{best.x, best.y, best.w, best.h});
            top_y = std::min(top_y, best.y);
            left = std::min(left, best.x);
            right = std::max(right, best.x + best.w);
            prev_x = best.x;
        }
        if (extra.empty()) {
            continue;  // 只有底钩、没有额外钩：不是 16/32
        }
        MultiRest item;
        item.extra_hooks = extra;
        item.rest.kind = extra.size() == 1 ? RestKind::kSixteenth : RestKind::kThirtySecond;
        const int bottom = hit.y + hit.h - 1;
        item.rest.box = common::Rect{left, top_y, right - left, bottom - top_y + 1};
        item.rest.x_ratio = binary.cols > 0
                                ? static_cast<float>((left + right) / 2.0 / binary.cols)
                                : 0.0f;
        item.rest.line_index = nearest_line_index(static_cast<double>(lowest), lines);
        item.rest.confidence = hit.score;
        out.push_back(std::move(item));
    }
    return out;
}

bool same_place_rest(const StaffRest& templated, const StaffRest& existing) {
    if (existing.kind != templated.kind) {
        return false;
    }
    const double existing_center = static_cast<double>(existing.box.x) + existing.box.width / 2.0;
    const double templated_center =
        static_cast<double>(templated.box.x) + templated.box.width / 2.0;
    const double center_gap =
        std::max(0.5 * std::max(existing.box.width, templated.box.width),
                 static_cast<double>(templated.box.width));
    if (std::abs(existing_center - templated_center) <= center_gap) {
        return true;
    }
    return staff::rect_overlap_ratio(templated.box, existing.box) >= 0.25;
}

}  // namespace

std::vector<StaffRest> match_rest_templates(const skeleton::MeasureCrop& crop,
                                            const StaffSymbols* symbols) {
    std::vector<StaffRest> rests;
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
            const int min_x = static_cast<int>(std::lround(std::min(
                {beam.quad[0].x, beam.quad[1].x, beam.quad[2].x, beam.quad[3].x})));
            const int max_x = static_cast<int>(std::lround(std::max(
                {beam.quad[0].x, beam.quad[1].x, beam.quad[2].x, beam.quad[3].x})));
            const int min_y = static_cast<int>(std::lround(std::min(
                {beam.quad[0].y, beam.quad[1].y, beam.quad[2].y, beam.quad[3].y})));
            const int max_y = static_cast<int>(std::lround(std::max(
                {beam.quad[0].y, beam.quad[1].y, beam.quad[2].y, beam.quad[3].y})));
            clear(common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1});
        }
    }
    const double scale = static_cast<double>(crop.deg) / 17.0;
    const auto near_note_x = [&](const TemplateScore& hit) {
        if (symbols == nullptr) {
            return false;
        }
        const double center_x = hit.x + hit.w / 2.0;
        const double radius = std::max(hit.w * 0.75, 0.6 * crop.deg);
        for (const NoteHead& head : symbols->noteheads) {
            if (std::abs(static_cast<double>(head.cx) - center_x) <= radius) {
                return true;
            }
        }
        for (const Stem& stem : symbols->stems) {
            if (std::abs(static_cast<double>(stem.x) - center_x) <= radius) {
                return true;
            }
        }
        return false;
    };
    const int quarter_w = std::max(3, static_cast<int>(std::lround(kQuarterW * scale)));
    const int quarter_h = std::max(3, static_cast<int>(std::lround(kQuarterH * scale)));
    const int eighth_w = std::max(3, static_cast<int>(std::lround(kEighthW * scale)));
    const int eighth_h = std::max(3, static_cast<int>(std::lround(kEighthH * scale)));
    const auto quarter = resample_template(kQuarterRows, kQuarterW, kQuarterH, quarter_w,
                                            quarter_h);
    const auto eighth = resample_template(kEighthRows, kEighthW, kEighthH, eighth_w,
                                           eighth_h);
    const std::vector<float>& lines = crop.staff_lines;
    const int middle = static_cast<int>(std::lround(lines[lines.size() / 2]));
    const int second_lowest = static_cast<int>(std::lround(lines[lines.size() - 2]));
    // 先认 16/32 的整组钩，再扫第二低线的八分：16/32 的“上钩”形状和八分一样，
    // 若先扫第二低线会把它当八分；这里用整组 bbox 抑制这类同字形重复。
    const std::vector<MultiRest> multi = find_multi_rests(binary, eighth, lines, crop.deg);
    std::vector<common::Rect> multi_boxes;
    multi_boxes.reserve(multi.size());
    for (const MultiRest& item : multi) {
        multi_boxes.push_back(item.rest.box);
    }
    const auto on_multi = [&multi_boxes](const TemplateScore& hit) {
        const common::Rect box{hit.x, hit.y, hit.w, hit.h};
        for (const common::Rect& multi_box : multi_boxes) {
            if (staff::rect_overlap_ratio(box, multi_box) >= 0.25) {
                return true;
            }
        }
        return false;
    };
    for (const TemplateScore& hit : scan_line(binary, quarter, middle, true)) {
        if (near_note_x(hit) || on_multi(hit)) {
            continue;
        }
        rests.push_back(make_rest(RestKind::kQuarter, hit, binary, lines, hit.score));
    }
    for (const TemplateScore& hit : scan_line(binary, eighth, second_lowest, false)) {
        if (near_note_x(hit) || on_multi(hit)) {
            continue;
        }
        rests.push_back(make_rest(RestKind::kEighth, hit, binary, lines, hit.score));
    }
    for (const MultiRest& item : multi) {
        rests.push_back(item.rest);
        StaffRest& added = rests.back();
        added.hook_boxes = item.extra_hooks;
    }
    std::sort(rests.begin(), rests.end(), [](const StaffRest& left, const StaffRest& right) {
        if (left.box.x != right.box.x) {
            return left.box.x < right.box.x;
        }
        return left.box.y < right.box.y;
    });
    return rests;
}

void merge_template_rests(std::vector<StaffRest>& rests, const skeleton::MeasureCrop& crop,
                          const StaffSymbols* symbols) {
    const std::vector<StaffRest> templated = match_rest_templates(crop, symbols);
    for (const StaffRest& hit : templated) {
        bool replaced = false;
        bool blocked = false;
        for (auto it = rests.begin(); it != rests.end();) {
            if (same_place_rest(hit, *it)) {
                it = rests.erase(it);
                replaced = true;
                continue;
            }
            // 同一个字形只能是一个休止：模板项和别的类型重叠说明结构法已经占了这个位置，
            // 不允许模板再加一个重复休止（全/二永远是结构法的，不能被覆盖）。
            if (staff::rect_overlap_ratio(hit.box, it->box) >= 0.25) {
                blocked = true;
            }
            ++it;
        }
        if (replaced || !blocked) {
            rests.push_back(hit);
        }
    }
}

}  // namespace aiaomr::measure::detail::rest
