#include "aiaomr/measure/api.hpp"

#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../../audit/evidence_semantics.hpp"
#include "../../audit/row_frame.hpp"
#include "../../internal.hpp"
#include "rest_dots.hpp"
#include "../rest_internal.hpp"
#include "rest_template.hpp"
#include "../staff_common.hpp"

// measure/staff：五线谱休止符机械读。主路径是线位 + 结构签名；四分/八分由模板严格匹配替换或补齐。
// 输入只读 MeasureCrop 的小节级字段（image/staff_lines/deg/index）与同层 TAB 结果。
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
    if (tab.abstain.has_value()) {
        // TAB 不可用时不把整格休止判死：放弃该约束，休止仍按结构信号读。
        return true;
    }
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
    const auto overlaps = [&box, reject_ratio](const common::Rect& other) {
        const int left = std::max(box.x, other.x);
        const int top = std::max(box.y, other.y);
        const int right = std::min(box.x1(), other.x1());
        const int bottom = std::min(box.y1(), other.y1());
        if (right <= left || bottom <= top) {
            return false;
        }
        const int intersection = (right - left) * (bottom - top);
        const int min_area = std::max(1, std::min(box.area(), other.area()));
        return static_cast<double>(intersection) / min_area >= reject_ratio;
    };
    for (const NoteHead& head : symbols.noteheads) {
        if (overlaps(head.box)) {
            return true;
        }
    }
    for (const Stem& stem : symbols.stems) {
        if (overlaps(stem.box)) {
            return true;
        }
    }
    return false;
}

bool overlaps_exclusion(const common::Rect& box, const std::vector<common::Rect>& exclusions) {
    for (const common::Rect& exclusion : exclusions) {
        const int left = std::max(box.x, exclusion.x);
        const int top = std::max(box.y, exclusion.y);
        const int right = std::min(box.x1(), exclusion.x1());
        const int bottom = std::min(box.y1(), exclusion.y1());
        if (right > left && bottom > top) {
            return true;
        }
    }
    return false;
}

bool in_type(const RestTypeSpec& spec, const detail::rest::Features& features) {
    const bool hooks_ok = features.hooks >= spec.hooks_min && features.hooks <= spec.hooks_max;
    return features.width_deg >= spec.width_min_deg && features.width_deg <= spec.width_max_deg &&
           features.height_deg >= spec.height_min_deg &&
           features.height_deg <= spec.height_max_deg && features.fill >= spec.fill_min &&
           features.fill <= spec.fill_max && features.aspect >= spec.aspect_min &&
           features.aspect <= spec.aspect_max && features.area_deg2 >= spec.area_min_deg2 &&
           features.area_deg2 <= spec.area_max_deg2 && hooks_ok;
}

}  // namespace

Result<RestData> read_rests(const skeleton::MeasureCrop& crop, const MeasureData& tab,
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
            skeleton::MeasureCrop sub;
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
                sub.glyph_exclusions.push_back(
                    common::Rect{exclusion.x - dx_row, exclusion.y - dy_row, exclusion.width,
                                 exclusion.height});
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
            merged.warnings.insert(merged.warnings.end(), rows_data.warnings.begin(),
                                   rows_data.warnings.end());
            if (rows_data.abstain.has_value()) {
                merged.warnings.push_back({"rest_row_abstained",
                                           "row: " + rows_data.abstain->reason,
                                           std::nullopt});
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
        data.warnings.push_back(
            {"rest_missing_staff_lines", "need 5 staff lines", std::nullopt});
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
        !crop.staff_local_box.empty() && crop.staff_local_box.width >= 0.2 * image.width;
    const double content_width_deg = has_content_box ? crop.staff_local_box.width / deg : 0.0;
    const double band_height =
        (lines.back() - lines.front()) + 2.0 * thresholds.global.band_pad_deg * deg;
    if (band_height < 2.0) {
        data.abstain = Abstain{"staff_band_too_small"};
        return data;
    }
    const std::vector<detail::rest::Component> components =
        detail::rest::find_components(image, lines, deg, thresholds);

    std::vector<StaffRest> rests;
    bool content_box_evidence_added = false;
    for (const detail::rest::Component& component : components) {
        const detail::rest::Features features =
            detail::rest::extract_features(component, lines, deg);

        // 符头/符干是休止的强负证据；小 pad 由调用方/review 处理，这里用 30% 重叠否决。
        if (symbols_in_crop != nullptr && overlaps_symbol(features.box, *symbols_in_crop, 0.30)) {
            data.evidence.push_back(
                {detail::kEvidenceRestNearNote, features.box, 0.0, "rest_near_note"});
            continue;
        }

        // 拍号排除区（系统内变更字形）：不参与休止判定。
        if (overlaps_exclusion(features.box, crop.glyph_exclusions)) {
            data.evidence.push_back(
                {detail::kEvidenceRestTimesigGlyph, features.box, 0.0, "timesig_glyph"});
            continue;
        }

        // 多小节休止条先排除：宽 >= 0.5 小节内容宽且高 <= 2.5deg；缺内容框时跳过并记 evidence。
        if (has_content_box && features.width_deg >= 0.5 * content_width_deg &&
            features.height_deg <= 2.5) {
            data.evidence.push_back(
                {detail::kEvidenceMultiRestBar, features.box, 0.0, "multi_rest_bar"});
            continue;
        }
        if (!has_content_box && features.height_deg <= 2.5 && !content_box_evidence_added) {
            data.evidence.push_back({kEvidenceContentBoxMissing, features.box, 0.0,
                                     "multi_rest_bar_threshold_skipped"});
            content_box_evidence_added = true;
        }
        if (features.width_deg < 0.25 && features.height_deg < 0.25) {
            continue;  // 附点/噪点：附点由 detect_rest_dots 单独识别
        }
        if (features.width_deg < thresholds.global.min_width_deg ||
            features.width_deg > thresholds.global.max_width_deg ||
            features.height_deg < thresholds.global.min_height_deg ||
            features.height_deg > thresholds.global.max_height_deg ||
            features.area_deg2 < thresholds.global.min_area_deg2) {
            data.evidence.push_back(
                {detail::kEvidenceRestShapeUnknown, features.box, 0.0, "size_gate"});
            continue;
        }
        if (!tab_clear(features.box, tab, image, thresholds.global.tab_pad_deg, deg)) {
            data.evidence.push_back(
                {detail::kEvidenceRestTabOverlap, features.box, 0.0, "rest_tab_overlap"});
            continue;
        }

        // 形态学只保留全/二（矩形族）。四分/八分/十六分及更短的钩族分类已删除：
        // 这几类改用模板路径（rest_template.*），不再靠字形结构签名猜。
        RestKind kind = RestKind::kUnknown;
        const RestTypeSpec& whole_spec = thresholds.types[0];
        const bool rect_family =
            features.fill >= whole_spec.fill_min && features.aspect >= whole_spec.aspect_min &&
            features.height_deg >= whole_spec.height_min_deg &&
            features.height_deg <= whole_spec.height_max_deg &&
            features.width_deg >= whole_spec.width_min_deg &&
            features.width_deg <= whole_spec.width_max_deg && features.hooks == 0;
        if (rect_family) {
            const bool hang =
                features.anchor == detail::rest::Features::Anchor::kHang && features.top_line == 1;
            const bool sit = features.anchor == detail::rest::Features::Anchor::kSit &&
                             features.bottom_line == 2;
            if (hang && sit) {
                if (std::abs(features.edge_top_deg - features.edge_bottom_deg) <= 0.1) {
                    data.evidence.push_back({detail::kEvidenceRestAmbiguousWholeHalf, features.box,
                                             0.0, "rest_ambiguous_whole_half"});
                    continue;
                }
                kind = features.edge_top_deg < features.edge_bottom_deg ? RestKind::kWhole
                                                                        : RestKind::kHalf;
            } else if (hang) {
                kind = RestKind::kWhole;
            } else if (sit) {
                kind = RestKind::kHalf;
            }
        }

        if (kind == RestKind::kUnknown) {
            data.evidence.push_back(
                {detail::kEvidenceRestShapeUnknown, features.box, 0.0, "rest_shape_unknown"});
            continue;
        }
        const RestTypeSpec& spec =
            thresholds.types[static_cast<std::size_t>(detail::rest::kind_index(kind))];
        if (!in_type(spec, features)) {
            data.evidence.push_back(
                {detail::kEvidenceRestShapeUnknown, features.box, 0.0, "type_signature"});
            continue;
        }

        StaffRest rest;
        rest.kind = kind;
        rest.box = features.box;
        rest.x_ratio = image.width > 0
                           ? static_cast<float>((features.box.x + features.box.width / 2.0) /
                                                image.width)
                           : 0.0f;
        rest.line_index = features.line_index;
        rest.anchor_line = kind == RestKind::kWhole
                               ? features.top_line
                               : (kind == RestKind::kHalf ? features.bottom_line : -1);
        rest.hook_boxes = features.hook_boxes;
        rest.confidence = 0.8;
        rests.push_back(rest);
    }

    // 模板路径读 crop.staff_lines/image；仅线位需 y 平移时给临时 crop（避免复制整格图）。
    const skeleton::MeasureCrop* template_crop = &crop;
    skeleton::MeasureCrop shifted_crop;
    if (line_offset_y != 0) {
        shifted_crop = crop;
        shifted_crop.staff_lines = lines;
        template_crop = &shifted_crop;
    }
    detail::rest::merge_template_rests(rests, *template_crop, symbols_in_crop);

    // 整小节休止：全休止、居中、且本格无其它休止与 TAB 数字。
    for (StaffRest& rest : rests) {
        if (rest.kind != RestKind::kWhole || !tab_available || !tab.columns.empty() ||
            !tab.evidence.empty()) {
            continue;
        }
        // M-74：整小节休止居中按内容框中心判；内容框为空时回退旧行为并记 evidence。
        const double center = static_cast<double>(rest.box.x) + rest.box.width / 2.0;
        // staff_local_box 相对 MeasureCrop.image，用其横向范围近似小节内容区。
        const common::Rect content_box = crop.staff_local_box;
        const bool has_content =
            !content_box.empty() && content_box.width >= 0.2 * image.width;
        const double content_center = has_content
                                          ? content_box.x + content_box.width / 2.0
                                          : image.width / 2.0;
        const double tolerance =
            has_content ? 0.1 * static_cast<double>(content_box.width)
                        : 0.1 * static_cast<double>(image.width);
        const bool centered = std::abs(center - content_center) <= tolerance;
        if (!has_content) {
            data.evidence.push_back(
                {detail::kEvidenceFullBarFallback, rest.box, 0.0, "no_content_box"});
        }
        const bool only = rests.size() == 1;
        rest.full_bar = centered && only;
    }

    std::stable_sort(rests.begin(), rests.end(), [](const StaffRest& left, const StaffRest& right) {
        if (left.box.x != right.box.x) {
            return left.box.x < right.box.x;
        }
        return left.box.y < right.box.y;
    });
    data.rests = std::move(rests);
    if (!data.rests.empty()) {
        cv::Mat gray = detail::staff::to_gray(image);
        cv::Mat binary = detail::staff::binary_ink(gray);
        detail::staff::detect_rest_dots(binary, deg, lines, data.rests);
    }
    return data;
}

common::Json to_json(const RestData& data) {
    common::Json json;
    json["index"] = data.index;
    common::Json rests = common::Json::array();
    for (const StaffRest& rest : data.rests) {
        common::Json hooks = common::Json::array();
        for (const common::Rect& hook : rest.hook_boxes) {
            hooks.push_back(common::Json::array({hook.x, hook.y, hook.x1(), hook.y1()}));
        }
        common::Json dot_boxes = common::Json::array();
        for (const common::Rect& dot : rest.dot_boxes) {
            dot_boxes.push_back(common::Json::array({dot.x, dot.y, dot.x1(), dot.y1()}));
        }
        rests.push_back(common::Json{
            {"kind", detail::rest::kind_name(rest.kind)},
            {"box", common::Json::array({rest.box.x, rest.box.y, rest.box.x1(), rest.box.y1()})},
            {"x_ratio", common::json_number(rest.x_ratio)},
            {"line_index", rest.line_index},
            {"anchor_line", rest.anchor_line},
            {"full_bar", rest.full_bar},
            {"hook_boxes", std::move(hooks)},
            {"dotted", rest.dotted},
            {"dot_count", rest.dot_count},
            {"dot_boxes", std::move(dot_boxes)},
            {"confidence", common::json_number(rest.confidence)}});
    }
    json["rests"] = std::move(rests);
    common::Json evidence = common::Json::array();
    for (const Evidence& item : data.evidence) {
        evidence.push_back(common::Json{
            {"kind", item.kind},
            {"box", common::Json::array({item.box.x, item.box.y, item.box.x1(), item.box.y1()})},
            {"label", item.label},
            {"confidence", common::json_number(item.confidence)}});
    }
    json["evidence"] = std::move(evidence);
    if (data.abstain.has_value()) {
        json["abstain"] = common::Json{{"reason", data.abstain->reason}};
    } else {
        json["abstain"] = nullptr;
    }
    common::Json warnings = common::Json::array();
    for (const Warning& warning : data.warnings) {
        warnings.push_back(detail::warning_json(warning));
    }
    json["warnings"] = std::move(warnings);
    return json;
}

common::Json to_json_rests(const MeasureResult& result) {
    common::Json json;
    json["schema_version"] = 1;
    json["layer"] = "measure";
    // 序列化适配：从 cells 里只挑有休止子结果的格子，按旧键 rests 重组。
    // 先按 cells 顺序统计（等价旧 result.rests 的插入顺序），再按各自 index 稳定排序写出。
    int rests_total = 0;
    int abstained = 0;
    int cells = 0;
    std::vector<const RestData*> sorted;
    sorted.reserve(result.cells.size());
    for (const MeasureCell& cell : result.cells) {
        if (!cell.rests.has_value()) {
            continue;
        }
        const RestData& data = *cell.rests;
        ++cells;
        rests_total += static_cast<int>(data.rests.size());
        abstained += data.abstain.has_value() ? 1 : 0;
        sorted.push_back(&data);
    }
    json["summary"] =
        common::Json{{"cells", cells}, {"rests", rests_total}, {"abstained", abstained}};
    std::stable_sort(sorted.begin(), sorted.end(), [](const RestData* left, const RestData* right) {
        return left->index < right->index;
    });
    common::Json cells_json = common::Json::array();
    for (const RestData* data : sorted) {
        cells_json.push_back(to_json(*data));
    }
    json["rests"] = std::move(cells_json);
    return json;
}

}  // namespace aiaomr::measure
