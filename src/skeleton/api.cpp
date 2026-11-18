#include "aiaomr/skeleton/api.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <utility>
#include <vector>

#include "internal.hpp"

namespace aiaomr::skeleton {
namespace {

void add_warning(SkeletonResult& result, std::string code, std::string message,
                 std::optional<common::Rect> where = std::nullopt) {
    result.warnings.push_back({std::move(code), std::move(message), where});
}

// 裁片纵向（上下）外扩 margin_deg；横向不外扩（左右边界装饰在 crop_box 里裁掉）。
common::Rect expand_box_vertical(const common::Rect& box, double margin_deg, float deg,
                                 int page_height) {
    const int margin = std::max(1, static_cast<int>(std::lround(margin_deg * deg)));
    const int y0 = std::max(0, box.y - margin);
    const int y1 = std::min(page_height, box.y1() + margin);
    return common::Rect{box.x, y0, box.width, std::max(0, y1 - y0)};
}

}  // namespace

namespace {

// header 裁除：系统首格 x0 提到 header（谱号/调号/拍号）右缘，其余格不动。
// 返回是否真的裁了。
bool clip_header(std::vector<common::Rect>& boxes, int header_right, float deg) {
    if (boxes.empty() || header_right <= 0) {
        return false;
    }
    common::Rect& first = boxes.front();
    const int pad = std::max(2, static_cast<int>(std::lround(0.2 * deg)));
    const int limit = first.x1() - std::max(4, static_cast<int>(first.width / 8));
    const int x0 = std::min(header_right + pad, limit);
    if (x0 <= first.x) {
        return false;
    }
    first.width = first.x1() - x0;
    first.x = x0;
    return true;
}

}  // namespace

namespace detail {
namespace {

int to_global_box(const std::vector<int>& box_global, int box) {
    if (box < 0 || static_cast<std::size_t>(box) >= box_global.size()) {
        return 0;
    }
    return box_global[static_cast<std::size_t>(box)];
}

// warning 的 where：取该显示格裁片框（已裁 header/边界装饰，仅作定位参考）。
std::optional<common::Rect> measure_where(const SkeletonResult& result, int measure) {
    for (const MeasureCrop& crop : result.measures) {
        if (crop.index == measure) {
            return crop.box;
        }
    }
    return std::nullopt;
}

}  // namespace

// 系统局部记号 → 全曲显示格编号（SkeletonResult 只存全局编号）。
void map_system_marks(SkeletonResult& result, const StructureMarks& marks,
                      const std::vector<int>& box_global) {
    for (const BarlineHit& hit : marks.barlines) {
        const int measure = to_global_box(box_global, hit.box);
        if (measure <= 0) {
            continue;
        }
        // left_edge=true 是该格左缘（反复段起始 |:）→ side=start；否则右缘 → side=end。
        result.meta.barlines.push_back(
            {measure, hit.kind, hit.left_edge ? BarlineSide::kStart : BarlineSide::kEnd});
    }
    for (const RepeatHit& hit : marks.repeats) {
        const int measure = to_global_box(box_global, hit.box);
        if (measure > 0) {
            result.meta.repeat_counts.push_back({measure, hit.times});
        }
    }
    for (const EndingHit& hit : marks.endings) {
        const int from = to_global_box(box_global, hit.from_box);
        int to = to_global_box(box_global, hit.to_box);
        if (to <= 0) {
            to = from;
        }
        if (from > 0) {
            result.meta.endings.push_back({from, to, hit.pass});
        }
    }
    for (const NavigationHit& hit : marks.navigations) {
        const int measure = to_global_box(box_global, hit.box);
        if (measure > 0) {
            result.meta.navigations.push_back({measure, hit.kind});
        }
    }
}

void normalize_barlines(SkeletonResult& result) {
    std::vector<BarlineMark>& barlines = result.meta.barlines;
    // 确定顺序：measure → side（start 先）→ kind。旧实现只按系统内 box 顺序，跨系统/同格
    // 两条记录的先后不稳定；排序后 JSON 可 diff。
    std::stable_sort(barlines.begin(), barlines.end(),
                     [](const BarlineMark& a, const BarlineMark& b) {
                         if (a.measure != b.measure) {
                             return a.measure < b.measure;
                         }
                         if (a.side != b.side) {
                             return static_cast<int>(a.side) < static_cast<int>(b.side);
                         }
                         return static_cast<int>(a.kind) < static_cast<int>(b.kind);
                     });
    // 同一 (measure, side, kind) 只留一条（映射重复/多系统边界重叠时去重）。
    barlines.erase(std::unique(barlines.begin(), barlines.end(),
                               [](const BarlineMark& a, const BarlineMark& b) {
                                   return a.measure == b.measure && a.side == b.side &&
                                          a.kind == b.kind;
                               }),
                   barlines.end());

    // 反复自洽检查（只告警不失败）：start 入栈、end 出栈；:|: 结账后在同一 measure 重新开账。
    std::vector<int> open_starts;
    for (const BarlineMark& mark : barlines) {
        switch (mark.kind) {
            case BarlineKind::kRepeatStart:
                open_starts.push_back(mark.measure);
                break;
            case BarlineKind::kRepeatEnd:
                if (!open_starts.empty()) {
                    open_starts.pop_back();
                } else {
                    result.warnings.push_back(
                        {"repeat_unclosed",
                         "repeat_end at measure " + std::to_string(mark.measure) +
                             " without matching repeat_start",
                         measure_where(result, mark.measure)});
                }
                break;
            case BarlineKind::kRepeatBoth:
                if (!open_starts.empty()) {
                    open_starts.pop_back();
                } else {
                    result.warnings.push_back(
                        {"repeat_unclosed",
                         "repeat_both at measure " + std::to_string(mark.measure) +
                             " without matching repeat_start",
                         measure_where(result, mark.measure)});
                }
                open_starts.push_back(mark.measure + 1);
                break;
            default:
                break;
        }
    }
    for (const int measure : open_starts) {
        result.warnings.push_back(
            {"repeat_unclosed",
             "repeat_start at measure " + std::to_string(measure) +
                 " has no matching repeat_end (page/video range may be truncated)",
             measure_where(result, measure)});
    }
}

}  // namespace detail

namespace {

struct HeaderRef {
    int measure{0};
    detail::SystemHeader header;
};

// 全局 meta：首系统值 + 变化点；缺印不等于变化（只在 explicit 且不同时记变化）。
void finalize_meta(SkeletonResult& result, const std::vector<HeaderRef>& headers) {
    bool have_clef = false;
    Clef clef = Clef::kUnknown;
    bool have_key = false;
    KeySignature key;
    bool have_time = false;
    TimeSignature time;
    for (const HeaderRef& ref : headers) {
        const detail::SystemHeader& header = ref.header;
        if (header.clef_explicit && header.clef != Clef::kUnknown) {
            if (!have_clef) {
                clef = header.clef;
                have_clef = true;
                result.meta.clef = clef;
            } else if (header.clef != clef) {
                result.meta.clef_changes.push_back({ref.measure, header.clef});
                clef = header.clef;
            }
        }
        if (header.key_explicit) {
            if (!have_key) {
                key = KeySignature{ref.measure, header.key_fifths, header.key_major};
                have_key = true;
                result.meta.key = key;
            } else if (header.key_fifths != key.fifths || header.key_major != key.major) {
                key = KeySignature{ref.measure, header.key_fifths, header.key_major};
                result.meta.key_changes.push_back(key);
            }
        }
        if (header.time_explicit && header.beats > 0 && header.beat_type > 0) {
            if (!have_time) {
                time = TimeSignature{ref.measure, header.beats, header.beat_type};
                have_time = true;
                result.meta.time_signatures.push_back(time);
            } else if (header.beats != time.beats || header.beat_type != time.beat_type) {
                time = TimeSignature{ref.measure, header.beats, header.beat_type};
                result.meta.time_signatures.push_back(time);
            }
        }
    }
    if (!have_clef) {
        result.warnings.push_back({"clef_unknown", "system header clef not read", std::nullopt});
    }
    if (!have_key) {
        result.warnings.push_back({"key_unknown", "system header key not read", std::nullopt});
    }
    if (!have_time) {
        result.warnings.push_back({"time_unknown", "system header time not read", std::nullopt});
    }
    // 多小节休止：只记录有计数字形的格；first_measure 用印刷号（无则显示格号）。
    for (const MeasureCrop& measure : result.measures) {
        if (measure.multi_rest_count > 1) {
            result.meta.multi_rests.push_back(
                {measure.printed > 0 ? measure.printed : measure.index, measure.multi_rest_count});
        }
    }
}

}  // namespace

Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options) {
    SkeletonResult result;
    const SkeletonThresholds& thresholds = options.thresholds;
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: purified set has no pages");
    }
    int system_index = 0;
    int measure_index = 0;
    int expected_printed = 0;   // 印刷号链：上一格 printed + 该格展开小节数
    std::vector<HeaderRef> headers;
    for (std::size_t page_index = 0; page_index < set.pages.size(); ++page_index) {
        if (page_index >= static_cast<std::size_t>(std::max(1, options.max_pages))) {
            add_warning(result, "max_pages_exceeded", "page limit reached");
            break;
        }
        const purify::PurifiedPage& page = set.pages[page_index];

        const detail::Gray gray = detail::to_gray(page.image);
        if (gray.empty()) {
            add_warning(result, "page_invalid", "page has no decodable image");
            continue;
        }
        const common::Rect content = common::intersect(
            page.content, common::Rect{0, 0, gray.width, gray.height});
        if (content.empty()) {
            add_warning(result, "no_content", "page has no content box");
            continue;
        }
        const double cut = detail::adaptive_cut(gray);
        std::vector<detail::SystemCore> systems =
            detail::find_systems(gray, static_cast<int>(page_index), result.warnings,
                                 thresholds);
        if (std::getenv("AIAOMR_SKELETON_DEBUG") != nullptr) {
            std::fprintf(stderr, "[skeleton] page %d: %zu systems\n", static_cast<int>(page_index),
                         systems.size());
        }
        for (const detail::SystemCore& system : systems) {
            ++system_index;
            SystemLayout layout;
            layout.index = system_index;
            layout.page = static_cast<int>(page_index);
            layout.band = common::Rect{content.x, system.top, content.width,
                                       system.bottom - system.top};
            layout.deg = system.deg;
            layout.staff_lines = system.staff_lines;
            layout.tab_lines = system.tab_lines;
            result.meta.systems.push_back(layout);
            if (result.meta.string_count == 0) {
                result.meta.string_count = static_cast<int>(system.tab_lines.size());
            }
            std::vector<common::Rect> boxes = detail::find_measure_boxes(
                gray, system, content, cut, result.warnings, thresholds);
            if (std::getenv("AIAOMR_SKELETON_DEBUG") != nullptr) {
                std::fprintf(stderr, "[skeleton] sys %d boxes %zu\n", system_index, boxes.size());
            }
            if (boxes.empty()) {
                continue;
            }
            // S3/S4 hooks：检测函数由并行 stream 提供（internal.hpp 已声明）。
            const detail::SystemHeader header =
                detail::detect_system_header(gray, system, cut, thresholds);
            if (std::getenv("AIAOMR_SKELETON_DEBUG") != nullptr) {
                std::fprintf(stderr, "[skeleton] sys %d header done\n", system_index);
            }
            const detail::StructureMarks marks =
                detail::detect_structure_marks(gray, system, boxes, cut, thresholds);
            if (std::getenv("AIAOMR_SKELETON_DEBUG") != nullptr) {
                std::fprintf(stderr, "[skeleton] sys %d marks done\n", system_index);
            }
            const detail::PrintedChain printed = detail::detect_printed_chain(
                gray, system, boxes, cut, options.video_scale, thresholds);
            if (std::getenv("AIAOMR_SKELETON_DEBUG") != nullptr) {
                std::fprintf(stderr, "[skeleton] sys %d printed done\n", system_index);
            }
            for (const SkeletonWarning& warning : header.warnings) {
                result.warnings.push_back(warning);
            }
            for (const SkeletonWarning& warning : marks.warnings) {
                result.warnings.push_back(warning);
            }
            for (const SkeletonWarning& warning : printed.warnings) {
                result.warnings.push_back(warning);
            }
            const bool header_clipped = clip_header(boxes, header.header_right, system.deg);
            std::vector<int> box_global;
            box_global.reserve(boxes.size());
            for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
                const common::Rect& grid_box = boxes[box_index];
                if (measure_index >= options.max_measures) {
                    add_warning(result, "max_measures_exceeded", "measure limit reached",
                                grid_box);
                    break;
                }
                // 先裁掉左右边界装饰（小节线/反复记号圆点），再纵向外扩；横向不外扩，
                // 避免把邻格的小节线/反复记号带进裁片（M3 读 TAB 只需要小节内容）。
                common::Rect content = grid_box;
                const double trim_search = thresholds.crop.boundary_trim_search_deg;
                int trim_left = detail::decoration_trim_px(
                    gray, cut, system, content.x, +1, trim_search);
                int trim_right = detail::decoration_trim_px(
                    gray, cut, system, content.x1() - 1, -1, trim_search);
                // 反复记号 = 小节线 + 圆点，宽于普通小节线；像素法在"装饰宽到接近搜索窗"
                // 时会保守放弃，所以按 marks 的边界类型补足：
                // - left_edge=false 的 {box i, kind} 表示第 i 格右缘（与下一格共享边界）；
                // - left_edge=true 表示记号在第 i 格左缘（系统首 |: 等）。
                const auto bar_hit = [&marks](std::size_t box) -> const detail::BarlineHit* {
                    for (const detail::BarlineHit& hit : marks.barlines) {
                        if (hit.box == static_cast<int>(box)) {
                            return &hit;
                        }
                    }
                    return nullptr;
                };
                const int repeat_trim = static_cast<int>(std::lround(
                    (thresholds.marks.repeat_dot_reach_deg + 0.8) * system.deg));
                const detail::BarlineHit* own_hit = bar_hit(box_index);
                if (own_hit != nullptr && own_hit->left_edge &&
                    (own_hit->kind == BarlineKind::kRepeatStart ||
                     own_hit->kind == BarlineKind::kRepeatBoth)) {
                    trim_left = std::max(trim_left, repeat_trim);
                }
                if (box_index > 0) {
                    const detail::BarlineHit* prev_hit = bar_hit(box_index - 1);
                    if (prev_hit != nullptr && !prev_hit->left_edge &&
                        (prev_hit->kind == BarlineKind::kRepeatStart ||
                         prev_hit->kind == BarlineKind::kRepeatBoth)) {
                        trim_left = std::max(trim_left, repeat_trim);
                    }
                }
                if (own_hit != nullptr && !own_hit->left_edge &&
                    (own_hit->kind == BarlineKind::kRepeatEnd ||
                     own_hit->kind == BarlineKind::kRepeatBoth)) {
                    trim_right = std::max(trim_right, repeat_trim);
                }
                if (trim_left + trim_right < content.width - 4) {
                    content.x += trim_left;
                    content.width -= trim_left + trim_right;
                }
                const common::Rect box = expand_box_vertical(
                    content, thresholds.crop.crop_margin_deg, system.deg, gray.height);
                common::Image crop = detail::crop_image(page.image, box);
                if (crop.empty()) {
                    add_warning(result, "measure_crop_empty", "measure crop is empty", box);
                    box_global.push_back(0);
                    continue;
                }
                if (crop.width > thresholds.crop.max_crop_px ||
                    crop.height > thresholds.crop.max_crop_px) {
                    add_warning(result, "crop_scaled", "crop exceeds max_crop_px (not scaled in M2)",
                                box);
                }
                ++measure_index;
                MeasureCrop measure;
                measure.index = measure_index;
                measure.page = static_cast<int>(page_index);
                measure.system = system_index;
                measure.box = box;
                measure.deg = system.deg;
                measure.multi_rest_count = 1;
                measure.header_clipped = header_clipped && box_index == 0;
                if (box_index < printed.boxes.size()) {
                    const detail::BoxPrinted& info = printed.boxes[box_index];
                    measure.printed = info.printed;
                    if (info.count_digit > 1) {
                        measure.multi_rest_count = info.count_digit;
                    }
                    if (measure.printed > 0) {
                        if (expected_printed > 0 && measure.printed != expected_printed) {
                            add_warning(result, "printed_chain_broken",
                                        "printed " + std::to_string(measure.printed) +
                                            " != expected " + std::to_string(expected_printed),
                                        box);
                        }
                        expected_printed = measure.printed + measure.multi_rest_count;
                    }
                }
                for (const float y : system.staff_lines) {
                    measure.staff_lines.push_back(y - static_cast<float>(box.y));
                }
                for (const float y : system.tab_lines) {
                    measure.tab_lines.push_back(y - static_cast<float>(box.y));
                }
                measure.image = std::move(crop);
                box_global.push_back(measure.index);
                result.measures.push_back(std::move(measure));
            }
            detail::map_system_marks(result, marks, box_global);
            headers.push_back(
                HeaderRef{box_global.empty() ? 0 : box_global.front(), header});
        }
    }
    if (result.meta.systems.empty()) {
        std::string detail = "skeleton: no system found on any page";
        for (const SkeletonWarning& warning : result.warnings) {
            detail += "; " + warning.code + ": " + warning.message;
        }
        return common::make_error(common::ErrorCode::kSkeletonFailed, std::move(detail));
    }
    if (result.measures.empty()) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: no measure crop produced");
    }
    detail::normalize_barlines(result);
    finalize_meta(result, headers);
    return result;
}

namespace {

::nlohmann::json rect_json(const common::Rect& rect) {
    return ::nlohmann::json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

const char* clef_name(Clef clef) {
    switch (clef) {
        case Clef::kBass:
            return "bass";
        case Clef::kTreble:
            return "treble";
        case Clef::kUnknown:
        default:
            return "unknown";
    }
}

const char* barline_name(BarlineKind kind) {
    switch (kind) {
        case BarlineKind::kSingle:
            return "single";
        case BarlineKind::kDouble:
            return "double";
        case BarlineKind::kFinal:
            return "final";
        case BarlineKind::kRepeatStart:
            return "repeat_start";
        case BarlineKind::kRepeatEnd:
            return "repeat_end";
        case BarlineKind::kRepeatBoth:
            return "repeat_both";
    }
    return "single";
}

const char* barline_side_name(BarlineSide side) {
    switch (side) {
        case BarlineSide::kStart:
            return "start";
        case BarlineSide::kEnd:
            return "end";
    }
    return "end";
}

const char* navigation_name(NavigationKind kind) {
    switch (kind) {
        case NavigationKind::kSegno:
            return "segno";
        case NavigationKind::kCoda:
            return "coda";
        case NavigationKind::kFine:
            return "fine";
        case NavigationKind::kDc:
            return "dc";
        case NavigationKind::kDs:
            return "ds";
        case NavigationKind::kToCoda:
            return "to_coda";
    }
    return "segno";
}

}  // namespace

common::Json to_json(const SkeletonResult& result) {
    common::Json json;
    json["schema_version"] = 1;
    json["layer"] = "skeleton";
    json["string_count"] = result.meta.string_count;
    common::Json meta;
    meta["clef"] = clef_name(result.meta.clef);
    if (result.meta.key) {
        meta["key"] = common::Json{{"fifths", result.meta.key->fifths},
                                   {"major", result.meta.key->major}};
    } else {
        meta["key"] = nullptr;
    }
    common::Json clef_changes = common::Json::array();
    for (const ClefChange& change : result.meta.clef_changes) {
        clef_changes.push_back(common::Json{{"measure", change.measure},
                                            {"clef", clef_name(change.clef)}});
    }
    meta["clef_changes"] = std::move(clef_changes);
    common::Json times = common::Json::array();
    for (const TimeSignature& signature : result.meta.time_signatures) {
        times.push_back(common::Json{{"measure", signature.measure},
                                     {"beats", signature.beats},
                                     {"beat_type", signature.beat_type}});
    }
    meta["time_signatures"] = std::move(times);
    common::Json keys = common::Json::array();
    for (const KeySignature& key : result.meta.key_changes) {
        keys.push_back(common::Json{{"measure", key.measure},
                                    {"fifths", key.fifths},
                                    {"major", key.major}});
    }
    meta["key_changes"] = std::move(keys);
    common::Json barlines = common::Json::array();
    for (const BarlineMark& mark : result.meta.barlines) {
        barlines.push_back(common::Json{{"measure", mark.measure},
                                        {"kind", barline_name(mark.kind)},
                                        {"side", barline_side_name(mark.side)}});
    }
    meta["barlines"] = std::move(barlines);
    common::Json repeats = common::Json::array();
    for (const RepeatMark& mark : result.meta.repeat_counts) {
        repeats.push_back(common::Json{{"measure", mark.measure}, {"times", mark.times}});
    }
    meta["repeat_counts"] = std::move(repeats);
    common::Json endings = common::Json::array();
    for (const EndingMark& mark : result.meta.endings) {
        endings.push_back(common::Json{{"from_measure", mark.from_measure},
                                       {"to_measure", mark.to_measure},
                                       {"pass", mark.pass}});
    }
    meta["endings"] = std::move(endings);
    common::Json navigations = common::Json::array();
    for (const NavigationMark& mark : result.meta.navigations) {
        navigations.push_back(common::Json{{"measure", mark.measure},
                                           {"kind", navigation_name(mark.kind)}});
    }
    meta["navigations"] = std::move(navigations);
    common::Json multi_rests = common::Json::array();
    for (const MultiRestMark& mark : result.meta.multi_rests) {
        multi_rests.push_back(common::Json{{"first_measure", mark.first_measure},
                                           {"count", mark.count}});
    }
    meta["multi_rests"] = std::move(multi_rests);
    json["meta"] = std::move(meta);
    common::Json systems = common::Json::array();
    for (const SystemLayout& system : result.meta.systems) {
        common::Json item;
        item["index"] = system.index;
        item["page"] = system.page;
        item["band"] = rect_json(system.band);
        item["deg"] = system.deg;
        item["staff_lines"] = system.staff_lines;
        item["tab_lines"] = system.tab_lines;
        systems.push_back(std::move(item));
    }
    json["systems"] = std::move(systems);
    common::Json measures = common::Json::array();
    for (const MeasureCrop& measure : result.measures) {
        common::Json item;
        item["index"] = measure.index;
        item["printed"] = measure.printed;
        item["page"] = measure.page;
        item["system"] = measure.system;
        item["box"] = rect_json(measure.box);
        item["deg"] = measure.deg;
        item["multi_rest_count"] = measure.multi_rest_count;
        item["header_clipped"] = measure.header_clipped;
        measures.push_back(std::move(item));
    }
    json["measures"] = std::move(measures);
    common::Json warnings = common::Json::array();
    for (const SkeletonWarning& warning : result.warnings) {
        common::Json item;
        item["code"] = warning.code;
        item["message"] = warning.message;
        warnings.push_back(std::move(item));
    }
    json["warnings"] = std::move(warnings);
    return json;
}

void dump(const SkeletonResult& result, const common::DumpOptions& options) {
    std::error_code error;
    std::filesystem::create_directories(options.dir, error);
    if (error) {
        return;
    }
    if (options.json) {
        std::ofstream stream(options.dir / "skeleton.json", std::ios::binary);
        if (stream) {
            stream << common::write_json_string(to_json(result)) << "\n";
        }
    }
    if (options.images) {
        int index = 0;
        for (const MeasureCrop& measure : result.measures) {
            ++index;
            if (measure.image.empty()) {
                continue;
            }
            const std::string name = "measure_" + std::to_string(index) + ".crop.png";
            (void)common::encode_png(measure.image, options.dir / name);
        }
    }
}

void review_dump(const purify::PurifiedSet& set, const SkeletonResult& result,
                 const common::DumpOptions& options) {
    detail::ReviewOptions review;
    review.dir = options.dir;
    review.images = options.images;
    review.json = options.json;
    detail::render_review(set, result, review);
}

}  // namespace aiaomr::skeleton