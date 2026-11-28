#include "aiaomr/skeleton/api.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "api_internal.hpp"
#include "internal.hpp"

// skeleton 编排：按页/系统检测结构，逐格出裁片（measure_cells.cpp），最后收口 meta。
// 序列化在 api_json.cpp；结构记号落表与拍号传播在 api_meta.cpp。
// V 视频截图（options.video_scale）的行顺序由 purify 跨帧拼接决定、不保证可靠：先收集
// 所有页的 system 行，用行首印刷小节号排序（缺号插值/stable），再按新顺序建 measure。

namespace aiaomr::skeleton {

void add_warning(SkeletonResult& result, std::string code, std::string message,
                 std::optional<common::Rect> where) {
    result.warnings.push_back({std::move(code), std::move(message), where});
}

namespace detail {

std::vector<int> sort_system_plans(std::vector<SystemPlanKey>& plans) {
    const int count = static_cast<int>(plans.size());
    std::vector<int> order(static_cast<std::size_t>(count));
    std::iota(order.begin(), order.end(), 0);
    if (count < 2) {
        if (count == 1) {
            plans[0].sort_key = plans[0].first_printed;
        }
        return order;
    }
    std::vector<int> known;
    known.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        if (plans[static_cast<std::size_t>(index)].first_printed > 0) {
            known.push_back(index);
        }
    }
    if (known.empty()) {
        // 全缺号：保持原顺序（sort_key 用 original_index，保证排序键与顺序一致）。
        for (int index = 0; index < count; ++index) {
            plans[static_cast<std::size_t>(index)].sort_key =
                plans[static_cast<std::size_t>(index)].original_index;
        }
        std::stable_sort(order.begin(), order.end(), [&plans](int left, int right) {
            if (plans[static_cast<std::size_t>(left)].sort_key !=
                plans[static_cast<std::size_t>(right)].sort_key) {
                return plans[static_cast<std::size_t>(left)].sort_key <
                       plans[static_cast<std::size_t>(right)].sort_key;
            }
            return plans[static_cast<std::size_t>(left)].original_index <
                   plans[static_cast<std::size_t>(right)].original_index;
        });
        return order;
    }
    for (int index = 0; index < count; ++index) {
        SystemPlanKey& plan = plans[static_cast<std::size_t>(index)];
        if (plan.first_printed > 0) {
            plan.sort_key = plan.first_printed;
            continue;
        }
        const auto next_it = std::upper_bound(known.begin(), known.end(), index);
        const bool have_prev = next_it != known.begin();
        const bool have_next = next_it != known.end();
        if (have_prev && have_next) {
            const int prev = *(next_it - 1);
            const int next = *next_it;
            const int prev_value = plans[static_cast<std::size_t>(prev)].first_printed;
            const int next_value = plans[static_cast<std::size_t>(next)].first_printed;
            // 整数线性插值；C++ 整数除法向零截断，正/负斜率都保持单调不跳。
            plan.sort_key = prev_value + (next_value - prev_value) * (index - prev) /
                                            (next - prev);
        } else if (have_prev) {
            const int prev = *(next_it - 1);
            plan.sort_key = plans[static_cast<std::size_t>(prev)].first_printed + (index - prev);
        } else {
            const int next = *next_it;
            plan.sort_key = plans[static_cast<std::size_t>(next)].first_printed - (next - index);
        }
    }
    std::stable_sort(order.begin(), order.end(), [&plans](int left, int right) {
        if (plans[static_cast<std::size_t>(left)].sort_key !=
            plans[static_cast<std::size_t>(right)].sort_key) {
            return plans[static_cast<std::size_t>(left)].sort_key <
                   plans[static_cast<std::size_t>(right)].sort_key;
        }
        return plans[static_cast<std::size_t>(left)].original_index <
               plans[static_cast<std::size_t>(right)].original_index;
    });
    return order;
}

}  // namespace detail

namespace {

using detail::HeaderRef;

// 精修半径：契约/计划要求“band 内 ±2 px 精修”，是几何口径而非可调阈值。
constexpr int kLinePolishRadiusPx = 2;
// 由近到远的搜索顺序：同墨量时优先保留离 purify 线位最近的行（确定性）。
constexpr std::array<int, 5> kLinePolishOffsets{0, -1, 1, -2, 2};

// 一条系统在本页的来源：旧检测或 purify systems[]（P3）。
struct ConsumedSystem {
    detail::SystemCore core;
    common::Rect band;
    bool from_purify{false};
    bool deg_estimated{false};
    std::vector<purify::MergePart> merged_from;
    double merge_confidence{1.0};
};

// 一页的运行期上下文（灰度/阈值/内容框）；V 排序时需要跨页保留所有页的灰度。
struct PageRuntime {
    const purify::PurifiedPage* page{nullptr};
    int page_index{0};
    detail::Gray gray;
    common::Rect content;
    double cut{0.0};
};

// 一个待处理的 system 行。V：先收集全部页的行、按印刷号排序后再处理；
// P/S：逐页收集后立即按原顺序处理（等价旧路径）。
struct SystemPlan {
    int page_index{0};
    std::size_t page_pos{0};      // 原页内顺序位置（0 起）
    ConsumedSystem consumed;
    std::vector<common::Rect> boxes;
    detail::PrintedChain printed;
    bool boxes_ready{false};
    bool printed_ready{false};
    int first_printed{0};         // 行首第一个 >0 印刷号（排序 key）；0=缺号
    int original_index{0};        // 跨页收集顺序（0 起）
};

// 在 band 内对每条行线做 ±2 px 墨迹行精修；只改 rows[].lines，不改 band/index/deg。
// 行内没有墨迹（带内空白/裁剪异常）时保留 purify 线位并整次 build 记一次 warning。
void polish_purify_rows(detail::SystemCore& system, const common::Rect& band,
                        const common::Rect& content, const detail::Gray& gray, double cut,
                        std::vector<SkeletonWarning>& warnings, bool& warned) {
    const int x0 = std::max({content.x, band.x, 0});
    const int x1 = std::min({content.x1(), band.x1(), gray.width});
    const int y0 = std::clamp(band.y, 0, gray.height);
    const int y1 = std::clamp(band.y1(), 0, gray.height);
    bool all_ok = x1 > x0 && y1 > y0;
    for (SystemRow& row : system.rows) {
        for (float& line : row.lines) {
            const int center = static_cast<int>(std::lround(line));
            int best_y = center;
            int best_ink = -1;
            for (const int delta : kLinePolishOffsets) {
                const int y = center + delta;
                if (y < y0 || y >= y1) {
                    continue;
                }
                int ink = 0;
                for (int x = x0; x < x1; ++x) {
                    ink += gray.at(x, y) < cut ? 1 : 0;
                }
                if (ink > best_ink) {
                    best_ink = ink;
                    best_y = y;
                }
            }
            if (best_ink <= 0) {
                all_ok = false;
                continue;
            }
            line = static_cast<float>(best_y);
        }
    }
    if (!all_ok && !warned) {
        warnings.push_back({"line_polish_failed",
                            "system line polish found no ink row; purify lines kept", band});
        warned = true;
    }
}

// purify::ScoreSystem → skeleton 内部 SystemCore：band/deg/rows 直接用 purify 的结果，
// downstream（小节切分/header/号/计数）仍走 skeleton 现有逻辑，坐标是当前净化页。
ConsumedSystem consume_purify_system(const purify::ScoreSystem& score, int page_index,
                                     const common::Rect& content, const detail::Gray& gray,
                                     double cut, const SkeletonOptions& options,
                                     std::vector<SkeletonWarning>& warnings, bool& polish_warned) {
    ConsumedSystem consumed;
    consumed.from_purify = true;
    consumed.band = score.band;
    consumed.deg_estimated = score.deg_estimated;
    consumed.merged_from = score.merged_from;
    consumed.merge_confidence = score.merge_confidence;
    detail::SystemCore& core = consumed.core;
    core.page = page_index;
    core.top = score.band.y;
    core.bottom = score.band.y1();
    core.deg = score.deg;
    for (const purify::RowLine& row : score.rows) {
        SystemRow system_row;
        system_row.kind = row.kind;
        system_row.lines = row.lines;
        if (row.kind == RowKind::kStaff && core.staff_lines.empty()) {
            core.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && core.tab_lines.empty()) {
            core.tab_lines = row.lines;
        }
        core.rows.push_back(std::move(system_row));
    }
    if (options.polish_system_lines) {
        polish_purify_rows(core, score.band, content, gray, cut, warnings, polish_warned);
    }
    // 精修后 rows[].lines 可能与 purify 原线位差 1–2 px；SystemCore 的 staff_lines/tab_lines
    // 必须与 rows 同步（printed 号带/小节切分都用它），否则行结构内部不一致。
    core.staff_lines.clear();
    core.tab_lines.clear();
    for (const SystemRow& row : core.rows) {
        if (row.kind == RowKind::kStaff && core.staff_lines.empty()) {
            core.staff_lines = row.lines;
        }
        if (row.kind == RowKind::kTab && core.tab_lines.empty()) {
            core.tab_lines = row.lines;
        }
    }
    return consumed;
}

// 一页的 system 收集：purify systems 优先；混合页/关开关时回退旧整页检测。
std::vector<ConsumedSystem> collect_page_systems(const purify::PurifiedPage& page, int page_index,
                                                 const common::Rect& content,
                                                 const detail::Gray& gray, double cut,
                                                 const SkeletonOptions& options,
                                                 bool any_purify_systems, bool& polish_warned,
                                                 SkeletonResult& result) {
    std::vector<ConsumedSystem> systems;
    if (options.systems_from_purify && !page.systems.empty()) {
        systems.reserve(page.systems.size());
        bool layout_conflict_reported = false;
        for (const purify::ScoreSystem& score : page.systems) {
            if (!options.layout_rows.empty() && !layout_conflict_reported) {
                std::vector<RowKind> purified_kinds;
                purified_kinds.reserve(score.rows.size());
                for (const purify::RowLine& row : score.rows) {
                    purified_kinds.push_back(row.kind);
                }
                if (purified_kinds != options.layout_rows) {
                    add_warning(result, "layout_conflict",
                                "layout_rows != purify systems rows; purify wins", score.band);
                    layout_conflict_reported = true;
                }
            }
            systems.push_back(consume_purify_system(score, page_index, content, gray, cut, options,
                                                    result.warnings, polish_warned));
        }
        return systems;
    }
    if (options.systems_from_purify && any_purify_systems) {
        // 混合页：其它页有 purify systems、本页为空 → 该页回退旧检测并记诊断。
        add_warning(result, "skeleton_legacy_system_detect",
                    "page " + std::to_string(page_index + 1) +
                        " has no purify systems; legacy detection used",
                    std::nullopt);
    }
    std::vector<detail::SystemCore> legacy =
        detail::find_systems(gray, page_index, result.warnings, options.thresholds,
                             options.layout_rows);
    systems.reserve(legacy.size());
    for (detail::SystemCore& core : legacy) {
        ConsumedSystem consumed;
        consumed.band = common::Rect{content.x, core.top, content.width,
                                     core.bottom - core.top};
        consumed.core = std::move(core);
        systems.push_back(std::move(consumed));
    }
    return systems;
}

// 懒计算 plan 的小节框（P/S 在处理方法里算，保持 warning 顺序与旧路径一致）。
void ensure_plan_boxes(SystemPlan& plan, const PageRuntime& page, const SkeletonOptions& options,
                       SkeletonResult& result) {
    if (plan.boxes_ready) {
        return;
    }
    plan.boxes = detail::find_measure_boxes(page.gray, plan.consumed.core, page.content, page.cut,
                                            result.warnings, options.thresholds);
    plan.boxes_ready = true;
}

// 懒计算印刷号链；行首第一个 >0 号作为该行排序 key（V 收集阶段用）。
void ensure_plan_printed(SystemPlan& plan, const PageRuntime& page,
                         const SkeletonOptions& options, SkeletonResult& result) {
    if (plan.printed_ready) {
        return;
    }
    plan.printed = detail::detect_printed_chain(page.gray, plan.consumed.core, plan.boxes,
                                                page.cut, options.video_scale,
                                                options.thresholds);
    plan.printed_ready = true;
    for (const detail::BoxPrinted& box : plan.printed.boxes) {
        if (box.printed > 0) {
            plan.first_printed = box.printed;
            break;
        }
    }
    for (const SkeletonWarning& warning : plan.printed.warnings) {
        result.warnings.push_back(warning);
    }
}

// 处理一个 system 行：layout/detection/cells/记号映射/header 回填。顺序与旧单页循环一致；
// neighbor_top/neighbor_bottom 是本行在页面上的上下硬边界（排序后不连续时退回 0/页高）。
void process_system_plan(SystemPlan& plan, const PageRuntime& page, int neighbor_top,
                         int neighbor_bottom, const SkeletonOptions& options,
                         SkeletonResult& result, std::vector<detail::HeaderRef>& headers,
                         std::vector<SignatureGlyph>& mid_measure_glyphs, int& system_index,
                         int& measure_index, int& expected_printed) {
    const int page_index = page.page_index;
    const detail::Gray& gray = page.gray;
    const SkeletonThresholds& thresholds = options.thresholds;
    const detail::SystemCore& system = plan.consumed.core;
    ++system_index;
    SystemLayout layout;
    layout.index = system_index;
    layout.page = page_index;
    layout.band = plan.consumed.band;
    if (!plan.consumed.from_purify) {
        layout.band = common::Rect{page.content.x, system.top, page.content.width,
                                   system.bottom - system.top};
    }
    layout.deg = system.deg;
    layout.rows = system.rows;
    layout.from_purify = plan.consumed.from_purify;
    layout.deg_estimated = plan.consumed.deg_estimated;
    layout.merged_from = plan.consumed.merged_from;
    layout.merge_confidence = plan.consumed.merge_confidence;
    result.meta.systems.push_back(layout);
    const int system_strings = [&system]() {
        for (const SystemRow& row : system.rows) {
            if (row.kind == RowKind::kTab) {
                return static_cast<int>(row.lines.size());
            }
        }
        return static_cast<int>(system.tab_lines.size());
    }();
    if (result.meta.string_count == 0) {
        result.meta.string_count = system_strings;
    } else if (system_strings > 0 && system_strings != result.meta.string_count) {
        // 弦数真相 = 每格裁片的 tab_lines；跨系统不一致时下游会按首系统读错列。
        // 只 warning 不改读数（是否裁切/漏弦交给下游各自的线位校验）。
        add_warning(result, "string_count_mismatch",
                    "system " + std::to_string(system_index) + ": TAB strings=" +
                        std::to_string(system_strings) + " != first system " +
                        std::to_string(result.meta.string_count),
                    layout.band);
    }
    ensure_plan_boxes(plan, page, options, result);
    if (plan.boxes.empty()) {
        return;
    }
    // S3/S4 hooks：检测函数由并行 stream 提供（internal.hpp 已声明）。
    const detail::SystemHeader header =
        detail::detect_system_header(gray, system, page.cut, thresholds, options.video_scale);
    const detail::StructureMarks marks =
        detail::detect_structure_marks(gray, system, plan.boxes, page.cut, thresholds);
    ensure_plan_printed(plan, page, options, result);
    for (const SkeletonWarning& warning : header.warnings) {
        result.warnings.push_back(warning);
    }
    for (const SkeletonWarning& warning : marks.warnings) {
        result.warnings.push_back(warning);
    }
    // 系统内拍号变更（小节线后）+ 系统末 courtesy；只记事件，不改下游。
    std::vector<SkeletonWarning> time_sig_warnings;
    std::vector<TimeSigEvent> time_events = detail::detect_time_signature_events(
        gray, system, plan.boxes, measure_index + 1, page.cut, thresholds, options.video_scale,
        &time_sig_warnings, &header);
    for (TimeSigEvent& event : time_events) {
        event.page = page_index + 1;
        event.system = system_index;
        result.meta.time_sig_events.push_back(event);
    }
    for (const SkeletonWarning& warning : time_sig_warnings) {
        result.warnings.push_back(warning);
    }
    // 单 staff 行整格左移 / 多 staff 行逐行切线；再把 header 逐行结果回填到 layout。
    const detail::HeaderCut header_cut =
        detail::cut_system_header(gray, system, header, plan.boxes, page.content, page.cut, result);
    // header 字形（review 用；measure 号由首格回填）与逐小节左缘签名字形（裁切用）。
    const std::vector<SignatureGlyph> header_glyphs =
        detail::header_signature_glyphs(header);
    const std::vector<std::vector<SignatureGlyph>> box_signatures =
        detail::detect_measure_signature_glyphs(gray, system, plan.boxes, page.cut, thresholds,
                                                options.video_scale);
    detail::apply_row_headers(result.meta.systems.back(), header);
    const detail::CellContext cell{
        gray,
        page.page->image,
        system,
        marks,
        plan.printed,
        plan.boxes,
        header_cut,
        thresholds,
        page.cut,
        page_index,
        system_index,
        neighbor_top,
        neighbor_bottom,
        options.keep_crop_sub_images,
        &box_signatures,
    };
    std::vector<int> box_global;
    box_global.reserve(plan.boxes.size());
    for (std::size_t box_index = 0; box_index < plan.boxes.size(); ++box_index) {
        if (measure_index >= options.max_measures) {
            add_warning(result, "max_measures_exceeded", "measure limit reached",
                        plan.boxes[box_index]);
            break;
        }
        MeasureCrop measure;
        if (!detail::build_measure_cell(cell, box_index, measure_index, expected_printed, result,
                                        measure)) {
            box_global.push_back(0);
            continue;
        }
        box_global.push_back(measure.index);
        for (SignatureGlyph glyph : box_signatures[box_index]) {
            glyph.measure = measure.index;
            glyph.page = page_index + 1;
            glyph.system = system_index;
            mid_measure_glyphs.push_back(glyph);
            result.meta.signature_glyphs.push_back(glyph);
        }
        result.measures.push_back(std::move(measure));
    }
    detail::map_system_marks(result, marks, box_global);
    int first_measure = 0;
    for (const int value : box_global) {
        if (value > 0) {
            first_measure = value;
            break;
        }
    }
    if (first_measure > 0) {
        for (SignatureGlyph glyph : header_glyphs) {
            glyph.measure = first_measure;
            glyph.page = page_index + 1;
            glyph.system = system_index;
            result.meta.signature_glyphs.push_back(glyph);
        }
    }
    headers.push_back(detail::HeaderRef{box_global.empty() ? 0 : box_global.front(), header});
}

// 全局 meta：首系统值 + 变化点；缺印不等于变化（只在 explicit 且不同时记变化）。
void finalize_meta(SkeletonResult& result, const std::vector<detail::HeaderRef>& headers) {
    bool have_clef = false;
    Clef clef = Clef::kUnknown;
    bool have_key = false;
    KeySignature key;
    for (const HeaderRef& ref : headers) {
        const detail::RowHeader& header = ref.header.first_staff_row();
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
    }
    const bool have_time = !result.meta.time_signatures.empty();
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

// 重排 warning 摘要：只列发生位置变化的行（orig->new），太多时截断。
std::string reorder_summary(const std::vector<int>& order) {
    std::string message = "systems reordered by printed number:";
    int shown = 0;
    for (std::size_t position = 0; position < order.size(); ++position) {
        const int original = order[position];
        if (original == static_cast<int>(position)) {
            continue;
        }
        if (shown >= 16) {
            message += " ...";
            break;
        }
        message += " orig" + std::to_string(original + 1) + "->new" +
                   std::to_string(position + 1);
        ++shown;
    }
    return message;
}

}  // namespace

Result<SkeletonResult> build_skeleton(const purify::PurifiedSet& set,
                                      const SkeletonOptions& options) {
    SkeletonResult result;
    if (set.pages.empty()) {
        return common::make_error(common::ErrorCode::kSkeletonFailed,
                                  "skeleton: purified set has no pages");
    }
    int system_index = 0;
    int measure_index = 0;
    int expected_printed = 0;   // 印刷号链：上一格 printed + 该格展开小节数
    // P3：整集是否真的带了 purify systems（混合页诊断与 contract 输出条件都用它）。
    const bool any_purify_systems =
        options.systems_from_purify &&
        std::any_of(set.pages.begin(), set.pages.end(),
                    [](const purify::PurifiedPage& page) { return !page.systems.empty(); });
    if (!options.systems_from_purify) {
        // 调用方显式要求旧路径：整次 build 只记一次，避免每页刷屏（P5 前兜底开关）。
        add_warning(result, "skeleton_legacy_system_detect",
                    "systems_from_purify=false; legacy whole-page detection used", std::nullopt);
    }
    bool polish_warned = false;
    std::vector<detail::HeaderRef> headers;
    // 系统内换调/换谱号/换拍号字形：用于补 meta.clef_changes/key_changes。
    std::vector<SignatureGlyph> mid_measure_glyphs;
    // 只有 V 视频截图需要按内容重排行；P/S 保持逐页原顺序处理（现有硬门基线）。
    const bool sort_systems = options.video_scale;
    std::vector<SystemPlan> plans;             // V：跨页全部行；P/S：单页临时
    std::vector<PageRuntime> page_runtime(set.pages.size());   // V：跨页保留灰度
    for (std::size_t page_index = 0; page_index < set.pages.size(); ++page_index) {
        if (page_index >= static_cast<std::size_t>(std::max(1, options.max_pages))) {
            add_warning(result, "max_pages_exceeded", "page limit reached");
            break;
        }
        const purify::PurifiedPage& page = set.pages[page_index];
        PageRuntime runtime;
        runtime.page = &page;
        runtime.page_index = static_cast<int>(page_index);
        runtime.gray = detail::to_gray(page.image);
        if (runtime.gray.empty()) {
            add_warning(result, "page_invalid", "page has no decodable image");
            continue;
        }
        runtime.content = common::intersect(
            page.content, common::Rect{0, 0, runtime.gray.width, runtime.gray.height});
        if (runtime.content.empty()) {
            add_warning(result, "no_content", "page has no content box");
            continue;
        }
        runtime.cut = detail::adaptive_cut(runtime.gray);
        std::vector<ConsumedSystem> systems = collect_page_systems(
            page, static_cast<int>(page_index), runtime.content, runtime.gray, runtime.cut,
            options, any_purify_systems, polish_warned, result);
        if (!sort_systems) {
            // P/S 原路径：本页按原顺序直接处理，邻接边界取本页相邻行（与旧行为一致）。
            std::vector<SystemPlan> page_plans;
            page_plans.reserve(systems.size());
            for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
                SystemPlan plan;
                plan.page_index = static_cast<int>(page_index);
                plan.page_pos = system_pos;
                plan.consumed = std::move(systems[system_pos]);
                page_plans.push_back(std::move(plan));
            }
            for (std::size_t system_pos = 0; system_pos < page_plans.size(); ++system_pos) {
                const int neighbor_top =
                    system_pos > 0 ? page_plans[system_pos - 1].consumed.core.bottom : 0;
                const int neighbor_bottom = system_pos + 1 < page_plans.size()
                                                ? page_plans[system_pos + 1].consumed.core.top
                                                : runtime.gray.height;
                process_system_plan(page_plans[system_pos], runtime, neighbor_top,
                                    neighbor_bottom, options, result, headers,
                                    mid_measure_glyphs, system_index, measure_index,
                                    expected_printed);
            }
            continue;
        }
        // V：本页灰度留着，稍后跨页排序后再处理。
        page_runtime[page_index] = std::move(runtime);
        for (std::size_t system_pos = 0; system_pos < systems.size(); ++system_pos) {
            SystemPlan plan;
            plan.page_index = static_cast<int>(page_index);
            plan.page_pos = system_pos;
            plan.consumed = std::move(systems[system_pos]);
            plan.original_index = static_cast<int>(plans.size());
            plans.push_back(std::move(plan));
        }
    }
    if (sort_systems && !plans.empty()) {
        // 收集阶段先算好每行小节框与号链（排序 key = 行首第一个 >0 印刷号）。
        std::vector<detail::SystemPlanKey> keys;
        keys.reserve(plans.size());
        for (SystemPlan& plan : plans) {
            const PageRuntime& page = page_runtime[static_cast<std::size_t>(plan.page_index)];
            ensure_plan_boxes(plan, page, options, result);
            ensure_plan_printed(plan, page, options, result);
            detail::SystemPlanKey key;
            key.first_printed = plan.first_printed;
            key.original_index = plan.original_index;
            keys.push_back(key);
        }
        const std::vector<int> order = detail::sort_system_plans(keys);
        if (order.size() != plans.size()) {
            // 防御：排序必须返回全部行的排列；否则退回收集顺序处理。
            add_warning(result, "systems_reorder_failed",
                        "system plan sort returned partial order; original order kept",
                        std::nullopt);
        }
        bool reordered = false;
        for (std::size_t position = 0; position < order.size(); ++position) {
            if (order[position] != static_cast<int>(position)) {
                reordered = true;
                break;
            }
        }
        if (reordered) {
            add_warning(result, "systems_reordered", reorder_summary(order), std::nullopt);
        }
        for (std::size_t position = 0; position < order.size(); ++position) {
            SystemPlan& plan = plans[static_cast<std::size_t>(order[position])];
            PageRuntime& page = page_runtime[static_cast<std::size_t>(plan.page_index)];
            // 邻接行只在本行自己的页内且原顺序相邻时才作为上下硬边界；否则退回 0/页高，
            // 避免用另一页/隔行的 band 切内容。
            int neighbor_top = 0;
            int neighbor_bottom = page.gray.height;
            if (position > 0) {
                const SystemPlan& prev = plans[static_cast<std::size_t>(order[position - 1])];
                if (prev.page_index == plan.page_index && prev.page_pos + 1 == plan.page_pos) {
                    neighbor_top = prev.consumed.core.bottom;
                }
            }
            if (position + 1 < order.size()) {
                const SystemPlan& next = plans[static_cast<std::size_t>(order[position + 1])];
                if (next.page_index == plan.page_index && next.page_pos == plan.page_pos + 1) {
                    neighbor_bottom = next.consumed.core.top;
                }
            }
            process_system_plan(plan, page, neighbor_top, neighbor_bottom, options, result,
                                headers, mid_measure_glyphs, system_index, measure_index,
                                expected_printed);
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
    detail::propagate_time_signatures(result, headers);
    finalize_meta(result, headers);
    detail::apply_signature_meta_changes(result, mid_measure_glyphs);
    return result;
}

}  // namespace aiaomr::skeleton
