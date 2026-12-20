#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../../internal/evidence_semantics.hpp"
#include "../../internal/image.hpp"
#include "../../internal/row_frame.hpp"
#include "../../internal.hpp"
#include "rest_decision.hpp"
#include "../rest_internal.hpp"
#include "../staff_common.hpp"

// measure/staff：五线谱休止符机械读。whole/half 走线位锚定的小矩形结构门；四分/八分/
// 十六/三十二分由模板匹配产出并合并（64th 当前无检测产出）。
// 输入只读 MeasureInput 的小节级字段（image/staff_lines/deg/index/rows 等）与同层 TAB 结果。
// 所有长度阈值以五线间距 deg 为单位；判不准只进 evidence，整格不可扫才 Abstain。

namespace aiaomr::measure {
namespace {

constexpr int kStaffLineCount = 5;
// 缺内容框时多小节条门跳过并记诊断证据（未登记 kind → audit 默认 rejected）。
constexpr const char* kEvidenceContentBoxMissing = "rest_content_box_missing";

common::Error rest_failed(std::string message) {
    return common::make_error(common::ErrorCode::kMeasureFailed,
                              "measure/rests: " + std::move(message));
}

bool tab_clear(const common::Rect& box, const MeasureData& tab, const common::Image& image,
               double pad_deg, double deg) {
    // 纯观察：TAB 列/证据是否与小节框重叠；TAB abstain 时是否放弃该约束由 rest_decision 判定。
    const double x0 = box.x - pad_deg * deg;
    const double x1 = box.x1() + pad_deg * deg;
    for (const TabColumn& column : tab.columns) {
        const double x = static_cast<double>(column.x_ratio) * image.width;
        if (x >= x0 && x <= x1) {
            return false;
        }
    }
    for (const Evidence& item : tab.evidence) {
        if (item.box.x1() < x0 || item.box.x > x1) {
            continue;
        }
        return false;
    }
    return true;
}

bool overlaps_symbol(const common::Rect& box, const StaffSymbols& symbols, double reject_ratio) {
    for (const NoteHead& head : symbols.noteheads) {
        if (detail::staff::rect_overlap_ratio(box, head.box) >= reject_ratio) {
            return true;
        }
    }
    for (const Stem& stem : symbols.stems) {
        if (detail::staff::rect_overlap_ratio(box, stem.box) >= reject_ratio) {
            return true;
        }
    }
    return false;
}

bool overlaps_exclusion(const common::Rect& box, const std::vector<common::Rect>& exclusions) {
    for (const common::Rect& exclusion : exclusions) {
        if (detail::staff::rect_overlap_ratio(box, exclusion) > 0.0) {
            return true;
        }
    }
    return false;
}

} // namespace

Result<RestData> read_rests(const skeleton::MeasureInput& crop, const MeasureData& tab,
                            const RestOptions& options, const StaffSymbols* symbols) {
    const common::Image& image = crop.image;
    if (image.empty()) {
        return rest_failed("empty crop image");
    }
    if (const auto valid = common::validate_image(image); !valid) {
        return rest_failed("invalid crop image: " + valid.error().message);
    }
    if (!(crop.deg > 0.0f)) {
        return rest_failed("invalid deg: " + std::to_string(crop.deg));
    }

    RestData data;
    data.index = crop.index;
    // 多 staff 行逐行读休止再换算回裁片坐标合并；keep=false 时按 local_box 现裁。
    // 行图只含本行谱表带，避免邻行/灰底影响；行内符号框暂无行身份，先传 nullptr。
    std::vector<const skeleton::MeasureRow*> staff_rows;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (detail::is_symbol_staff_row(row)) {
            staff_rows.push_back(&row);
        }
    }
    if (staff_rows.size() > 1) {
        RestData merged;
        merged.index = crop.index;
        bool all_abstained = true;
        std::optional<Abstain> first_abstain;
        for (const skeleton::MeasureRow* row : staff_rows) {
            skeleton::MeasureInput sub;
            sub.index = crop.index;
            sub.deg = crop.deg;
            sub.box = row->box;
            // 行裁片可能缺席（keep_crop_sub_images=false）：按 local_box 从整格现裁。
            common::Image row_scratch;
            sub.image = detail::row_input(crop, *row, row_scratch);
            sub.staff_lines = row->lines;
            // 行图即本行内容区；显式内容框让多小节条门/整小节休止不再回退父格或页宽。
            sub.staff_local_box = common::Rect{0, 0, sub.image.width, sub.image.height};
            // 排除区是父裁片坐标：换算到本行裁片坐标（只影响 staff 行内字形检测）。
            const int dx_row = row->local_box.x;
            const int dy_row = row->local_box.y;
            for (const common::Rect& exclusion : crop.glyph_exclusions) {
                sub.glyph_exclusions.push_back(common::Rect{
                    exclusion.x - dx_row, exclusion.y - dy_row, exclusion.width, exclusion.height});
            }
            auto part = read_rests(sub, tab, options, nullptr);
            if (!part) {
                return part.error();
            }
            const RestData& rows_data = part.value();
            const float dx = static_cast<float>(row->local_box.x);
            const float dy = static_cast<float>(row->local_box.y);
            for (StaffRest rest : rows_data.rests) {
                rest.box.x += static_cast<int>(dx);
                rest.box.y += static_cast<int>(dy);
                for (common::Rect& hook : rest.hook_boxes) {
                    hook.x += static_cast<int>(dx);
                    hook.y += static_cast<int>(dy);
                }
                for (common::Rect& dot : rest.dot_boxes) {
                    dot.x += static_cast<int>(dx);
                    dot.y += static_cast<int>(dy);
                }
                merged.rests.push_back(rest);
            }
            for (Evidence evidence : rows_data.evidence) {
                evidence.box.x += static_cast<int>(dx);
                evidence.box.y += static_cast<int>(dy);
                merged.evidence.push_back(evidence);
            }
            // B6：多行系统的 rest trace 随行裁片平移合并（只观测）。
            for (DecisionTrace trace : rows_data.decision_trace) {
                if (trace.box.has_value()) {
                    trace.box->x += static_cast<int>(dx);
                    trace.box->y += static_cast<int>(dy);
                }
                merged.decision_trace.push_back(std::move(trace));
            }
            merged.warnings.insert(merged.warnings.end(), rows_data.warnings.begin(),
                                   rows_data.warnings.end());
            if (rows_data.abstain.has_value()) {
                merged.warnings.push_back(
                    {"rest_row_abstained", "row: " + rows_data.abstain->reason, std::nullopt});
                if (!first_abstain.has_value()) {
                    first_abstain = rows_data.abstain;
                }
            } else {
                all_abstained = false;
            }
        }
        // 只有所有 staff 行都不可扫才整格弃权；“本格没有休止”不是弃权。
        if (all_abstained && first_abstain.has_value()) {
            merged.abstain = first_abstain;
        }
        std::stable_sort(merged.rests.begin(), merged.rests.end(),
                         [](const StaffRest& left, const StaffRest& right) {
                             if (left.box.x != right.box.x) {
                                 return left.box.x < right.box.x;
                             }
                             return left.box.y < right.box.y;
                         });
        return merged;
    }
    // 单行休止读 crop.image 帧；staff_local_box.y≠0 时先平移线位（staff_lines 相对 staff 子图）。
    std::vector<float> lines = crop.staff_lines;
    const int line_offset_y = crop.staff_local_box.empty() ? 0 : crop.staff_local_box.y;
    if (line_offset_y != 0) {
        for (float& line : lines) {
            line += static_cast<float>(line_offset_y);
        }
    }
    // 单行符号在 staff 子图帧、rest 框在 crop.image 帧；重叠否决/模板擦除前先平移。
    StaffSymbols symbols_scratch;
    const StaffSymbols* symbols_in_crop = symbols;
    const int symbol_dx = crop.staff_local_box.empty() ? 0 : crop.staff_local_box.x;
    if (symbols != nullptr && (symbol_dx != 0 || line_offset_y != 0)) {
        symbols_scratch = *symbols;
        detail::shift_symbols_to_crop(symbols_scratch, symbol_dx, line_offset_y);
        symbols_in_crop = &symbols_scratch;
    }
    if (lines.size() != kStaffLineCount) {
        data.abstain = Abstain{"missing_staff_lines"};
        data.warnings.push_back({"rest_missing_staff_lines", "need 5 staff lines", std::nullopt});
        return data;
    }
    for (std::size_t index = 1; index < lines.size(); ++index) {
        if (!(lines[index] > lines[index - 1])) {
            return rest_failed("staff_lines not strictly increasing");
        }
    }
    if (tab.abstain.has_value()) {
        data.warnings.push_back(
            {"rest_tab_unavailable", "TAB abstained; TAB-clear constraint dropped", std::nullopt});
    }
    const bool tab_available = !tab.abstain.has_value();
    const RestThresholds& thresholds = options.thresholds;
    const double deg = crop.deg;
    // 小节内容宽取 skeleton staff_local_box（header/签名切线后）；缺框/过窄不拿整格页宽。
    const bool has_content_box =
        !crop.staff_local_box.empty() &&
        crop.staff_local_box.width >= detail::rest::kContentBoxMinWidthFraction * image.width;
    const double content_width_deg = has_content_box ? crop.staff_local_box.width / deg : 0.0;
    const double band_height =
        (lines.back() - lines.front()) + 2.0 * thresholds.global.band_pad_deg * deg;
    if (band_height < 2.0) {
        data.abstain = Abstain{"staff_band_too_small"};
        return data;
    }
    // 本格只做一次全图 Otsu：结构路径只用 gray，模板路径用 rich，附点用 full。
    const detail::InkMasks ink = detail::make_ink_masks(detail::to_gray(image));
    const std::vector<detail::rest::Component> components =
        detail::rest::find_components(ink.gray, lines, deg, thresholds);

    std::vector<StaffRest> rests;
    bool content_box_evidence_added = false;
    for (const detail::rest::Component& component : components) {
        const detail::rest::Features features =
            detail::rest::extract_features(component, lines, deg);

        // 这里只采集观察；具名 guard/证据由 rest decision 一次判定（失败只记首个未过 guard）。
        detail::rest::RestGlyphContext context;
        context.has_content_box = has_content_box;
        context.content_width_deg = content_width_deg;
        // 符头/符干是强负证据（30% 重叠否决）；拍号排除区是系统内变更字形。
        context.near_note =
            symbols_in_crop != nullptr && overlaps_symbol(features.box, *symbols_in_crop, 0.30);
        context.timesig_glyph = overlaps_exclusion(features.box, crop.glyph_exclusions);
        context.tab_abstain = !tab_available;
        context.tab_clear = tab_available &&
                            tab_clear(features.box, tab, image, thresholds.global.tab_pad_deg, deg);
        const detail::rest::RestGlyphDecision decision =
            detail::rest::evaluate_rest_glyph(features, context, thresholds);
        if (decision.content_box_missing && !content_box_evidence_added) {
            data.evidence.push_back({kEvidenceContentBoxMissing, features.box, 0.0,
                                     "multi_rest_bar_threshold_skipped"});
            content_box_evidence_added = true;
        }
        if (!decision.accepted) {
            if (decision.evidence_kind != nullptr && *decision.evidence_kind != '\0') {
                data.evidence.push_back(
                    {decision.evidence_kind, features.box, 0.0, decision.evidence_label});
            }
            continue;
        }
        StaffRest rest;
        rest.kind = decision.kind;
        rest.box = features.box;
        rest.x_ratio =
            image.width > 0
                ? static_cast<float>((features.box.x + features.box.width / 2.0) / image.width)
                : 0.0f;
        rest.line_index = features.line_index;
        rest.anchor_line = decision.anchor_line;
        rest.confidence = 0.8;
        rests.push_back(rest);
    }

    // 模板路径读 crop.staff_lines/image；仅线位需 y 平移时给临时输入（避免复制整格图）。
    const skeleton::MeasureInput* template_crop = &crop;
    skeleton::MeasureInput shifted_crop;
    if (line_offset_y != 0) {
        shifted_crop = crop;
        shifted_crop.staff_lines = lines;
        template_crop = &shifted_crop;
    }
    detail::rest::merge_template_rests(rests, *template_crop, symbols_in_crop, ink.ink_rich,
                                       &data.decision_trace);

    // 整小节休止 guard/缺内容框回退由 rest decision 给出，这里只应用结果与诊断证据。
    for (StaffRest& rest : rests) {
        const detail::rest::FullBarDecision decision = detail::rest::evaluate_full_bar(
            rest.kind, rest.box, tab_available, !tab.columns.empty() || !tab.evidence.empty(),
            image.width, static_cast<int>(rests.size()), crop.staff_local_box);
        rest.full_bar = decision.full_bar;
        if (decision.fallback_evidence) {
            data.evidence.push_back(
                {detail::kEvidenceFullBarFallback, rest.box, 0.0, "no_content_box"});
        }
    }

    std::stable_sort(rests.begin(), rests.end(), [](const StaffRest& left, const StaffRest& right) {
        if (left.box.x != right.box.x) {
            return left.box.x < right.box.x;
        }
        return left.box.y < right.box.y;
    });
    data.rests = std::move(rests);
    if (!data.rests.empty()) {
        detail::rest::detect_rest_dots(ink.ink_full, deg, lines, data.rests);
    }
    if (const auto trace =
            detail::rest::evaluate_tab_unavailable(tab_available, data.rests.size(), data.index)) {
        data.decision_trace.push_back(*trace);
    }
    return data;
}

} // namespace aiaomr::measure
