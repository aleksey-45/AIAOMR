#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../../internal/evidence_semantics.hpp"
#include "../../internal/dot_scan.hpp"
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

void detect_rest_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                      std::vector<StaffRest>& rests) {
    if (binary.empty() || deg <= 0.0 || rests.empty()) {
        return;
    }
    // 休止附点与音符附点共用同一候选集合；尺寸带复用 Dots 默认值（实测一致）。
    const cv::Mat glyph_ink = detail::staff::glyph_ink_without_staff_lines(binary, staff_lines);
    std::vector<detail::staff::DotCandidate> candidates =
        detail::staff::collect_dot_candidates_from_ink(glyph_ink, deg, StaffSymbolOptions::Dots{});
    if (candidates.empty()) {
        return;
    }

    for (StaffRest& rest : rests) {
        const double rest_center_y = rest.box.y + rest.box.height / 2.0;
        const double x_min = rest.box.x1() + 0.25 * deg;
        const double x_max = rest.box.x1() + 1.80 * deg;
        std::vector<std::size_t> matched;
        for (std::size_t index = 0; index < candidates.size(); ++index) {
            const detail::staff::DotCandidate& candidate = candidates[index];
            if (candidate.used) {
                continue;
            }
            if (candidate.center_x < x_min || candidate.center_x > x_max) {
                continue;
            }
            if (std::abs(candidate.center_y - rest_center_y) > 0.80 * deg) {
                continue;
            }
            matched.push_back(index);
        }
        if (matched.empty()) {
            continue;
        }
        std::stable_sort(matched.begin(), matched.end(), [&](std::size_t left, std::size_t right) {
            return candidates[left].center_x < candidates[right].center_x;
        });
        const std::size_t take = std::min<std::size_t>(matched.size(), 2);
        for (std::size_t k = 0; k < take; ++k) {
            detail::staff::DotCandidate& candidate = candidates[matched[k]];
            candidate.used = true;
            rest.dot_boxes.push_back(candidate.box);
            ++rest.dot_count;
        }
        rest.dotted = rest.dot_count > 0;
    }
}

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

// 单行（legacy / 行子裁片）休止核心：image 是 rest 坐标帧（legacy=crop.image；行读=行图），
// crop 只提供元数据/线位/排除区/内容框；ink 由调用方算好（cells.cpp 与 audit 共享同一张）。
// keep_ink_rich=true 时模板路径用 clone 保留 ink.ink_rich（audit 之后还要读未擦版本）。
Result<RestData> read_rests_legacy_from_image(const skeleton::MeasureInput& crop,
                                              const common::Image& image, const MeasureData& tab,
                                              const RestOptions& options,
                                              const StaffSymbols* symbols, detail::InkMasks& ink,
                                              bool keep_ink_rich) {
    RestData data;
    data.index = crop.index;
    // 单行休止读 image 帧；staff_local_box.y≠0 时先平移线位（staff_lines 相对 staff 子图）。
    std::vector<float> lines = crop.staff_lines;
    const int line_offset_y = crop.staff_local_box.empty() ? 0 : crop.staff_local_box.y;
    if (line_offset_y != 0) {
        for (float& line : lines) {
            line += static_cast<float>(line_offset_y);
        }
    }
    // 单行符号在 staff 子图帧、rest 框在 image 帧；重叠否决/模板擦除前先平移。
    StaffSymbols symbols_scratch;
    const StaffSymbols* symbols_in_crop = symbols;
    const int symbol_dx = crop.staff_local_box.empty() ? 0 : crop.staff_local_box.x;
    if (symbols != nullptr && (symbol_dx != 0 || line_offset_y != 0)) {
        // 休止读取只消费这四类几何（重叠否决用 noteheads/stems/accidentals，模板擦除用
        // noteheads/stems/beams，模板排除用 accidentals）；不拷 flags/connectors/slides/
        // traces 等大向量，避免整份 StaffSymbols 深拷。
        symbols_scratch.noteheads = symbols->noteheads;
        symbols_scratch.stems = symbols->stems;
        symbols_scratch.beams = symbols->beams;
        symbols_scratch.accidentals = symbols->accidentals;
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
    std::vector<detail::rest::Component> components =
        detail::rest::find_components(ink.gray, lines, deg, thresholds);
    // find_components 是 gray 的最后使用点；模板路径只用 rich、附点只用 full，提前释放 gray。
    ink.gray.release();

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
        context.accidental_glyph =
            symbols_in_crop != nullptr &&
            detail::rest::overlaps_accepted_accidental(features.box, symbols_in_crop->accidentals);
        context.timesig_glyph = overlaps_exclusion(features.box, crop.glyph_exclusions);
        context.band_clipped = component.touches_band_edge;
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
    // 模板路径会擦已检出符号框：保持共享给 audit 的 ink.ink_rich 时先 clone 一份，否则直接移交。
    cv::Mat template_ink = keep_ink_rich ? ink.ink_rich.clone() : std::move(ink.ink_rich);
    detail::rest::merge_template_rests(rests, *template_crop, symbols_in_crop,
                                       std::move(template_ink), components);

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
        detect_rest_dots(ink.ink_full, deg, lines, data.rests);
    }
    if (const auto trace =
            detail::rest::evaluate_tab_unavailable(tab_available, data.rests.size(), data.index)) {
        data.decision_trace.push_back(*trace);
    }
    return data;
}

} // namespace

namespace detail {

// T17：单个 kept staff 行的休止：构造行图子裁片 → 单行 rest 读取（row-local）→ 平移回
// crop.image 帧（per-row rests 与 MeasureCell.rests 同帧，供 T18B rhythm 消费）。不合并其它行；
// 不要求 TAB（非目标 staff-only 行传空 MeasureData）。行图直接引用传参，不深拷进 MeasureInput。
Result<RestData> read_rests_row_in_crop(const skeleton::MeasureInput& crop,
                                        const skeleton::MeasureRow& row, std::size_t row_index,
                                        const MeasureData& tab, const RestOptions& options,
                                        const StaffSymbols* symbols) {
    skeleton::MeasureInput sub;
    sub.index = crop.index;
    sub.deg = crop.deg;
    sub.box = row.box;
    common::Image row_scratch;
    const common::Image& row_image = row_input(crop, row, row_index, row_scratch);
    if (row_image.empty()) {
        return rest_failed("empty staff row image");
    }
    if (const auto valid = common::validate_image(row_image); !valid) {
        return rest_failed("invalid crop image: " + valid.error().message);
    }
    if (!(sub.deg > 0.0f)) {
        return rest_failed("invalid deg: " + std::to_string(sub.deg));
    }
    sub.staff_lines = row.lines;
    // 行图即本行内容区；显式内容框让多小节条门/整小节休止不回退父格或页宽。
    sub.staff_local_box = common::Rect{0, 0, row_image.width, row_image.height};
    const int dx = row.local_box.empty() ? 0 : row.local_box.x;
    const int dy = row.local_box.empty() ? 0 : row.local_box.y;
    for (const common::Rect& exclusion : crop.glyph_exclusions) {
        sub.glyph_exclusions.push_back(
            common::Rect{exclusion.x - dx, exclusion.y - dy, exclusion.width, exclusion.height});
    }
    detail::InkMasks ink = detail::make_ink_masks(detail::to_gray(row_image));
    auto part = read_rests_legacy_from_image(sub, row_image, tab, options, symbols, ink, false);
    if (!part) {
        return part.error();
    }
    RestData data = part.take();
    // 行图 row-local → crop.image 帧（rest 框/证据/trace 平移）。
    for (StaffRest& rest : data.rests) {
        rest.box.x += dx;
        rest.box.y += dy;
        for (common::Rect& hook : rest.hook_boxes) {
            hook.x += dx;
            hook.y += dy;
        }
        for (common::Rect& dot : rest.dot_boxes) {
            dot.x += dx;
            dot.y += dy;
        }
    }
    for (Evidence& evidence : data.evidence) {
        evidence.box.x += dx;
        evidence.box.y += dy;
    }
    for (DecisionTrace& trace : data.decision_trace) {
        if (trace.box.has_value()) {
            trace.box->x += dx;
            trace.box->y += dy;
        }
    }
    return data;
}

namespace rest {

Result<RestData> read_rests_with_ink(const skeleton::MeasureInput& crop, const MeasureData& tab,
                                     const RestOptions& options, const StaffSymbols* symbols,
                                     InkMasks& ink, bool keep_ink_rich) {
    return read_rests_legacy_from_image(crop, crop.image, tab, options, symbols, ink,
                                        keep_ink_rich);
}

} // namespace rest

} // namespace detail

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

    // T16/T17：目标链只读目标 staff 行（不合并）；per-row 全部行由 read_measure_rows 走
    // detail::read_rests_row_in_crop。
    if (!crop.rows.empty()) {
        const auto target = detail::target_staff_row_index(crop);
        if (!target) {
            return target.error();
        }
        const std::size_t row_index = static_cast<std::size_t>(target.value());
        return detail::read_rests_row_in_crop(crop, crop.rows[row_index], row_index, tab, options,
                                              symbols);
    }
    // 本格只做一次全图 Otsu：结构路径只用 gray，模板路径用 rich，附点用 full。
    detail::InkMasks ink = detail::make_ink_masks(detail::to_gray(image));
    return read_rests_legacy_from_image(crop, image, tab, options, symbols, ink, false);
}

} // namespace aiaomr::measure
