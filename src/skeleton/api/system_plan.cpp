#include "internal.hpp"

#include <string>
#include <utility>
#include <vector>

// 单个 system 行的处理：layout/detection/cells/记号映射/header 回填，warning 顺序与旧单页
// 循环一致。页面收集在 page.cpp，V 行顺序在 recover.cpp，整体编排在 build.cpp。

namespace aiaomr::skeleton::detail {

namespace {

// 窄首格被 clip_header 丢掉后，按旧 box 索引算出的系统局部结果要同步到新索引。
// 旧 box 0 是 header 残格：左缘反复记号并入新首格左缘；旧 0 的右缘边界现在就是新首格
// 左缘（普通小节线不记）；ending/navigation 的旧 0 钳到新 0；repeat 与旧 0 右缘边界随
// 残格丢弃。
void remap_marks_after_first_box_drop(StructureMarks& marks) {
    std::vector<BarlineHit> barlines;
    barlines.reserve(marks.barlines.size());
    for (BarlineHit hit : marks.barlines) {
        if (hit.box < 0) {
            continue;
        }
        if (hit.box == 0) {
            if (hit.left_edge) {
                barlines.push_back(hit);
            }
            continue;
        }
        --hit.box;
        barlines.push_back(hit);
    }
    marks.barlines = std::move(barlines);

    std::vector<RepeatHit> repeats;
    repeats.reserve(marks.repeats.size());
    for (RepeatHit hit : marks.repeats) {
        if (hit.box <= 0) {
            continue;
        }
        --hit.box;
        repeats.push_back(hit);
    }
    marks.repeats = std::move(repeats);

    std::vector<EndingHit> endings;
    endings.reserve(marks.endings.size());
    for (EndingHit hit : marks.endings) {
        if (hit.from_box < 0 || hit.to_box < 0) {
            continue;
        }
        const int from = hit.from_box == 0 ? 0 : hit.from_box - 1;
        const int to = hit.to_box == 0 ? 0 : hit.to_box - 1;
        if (to <= from) {
            continue;
        }
        hit.from_box = from;
        hit.to_box = to;
        endings.push_back(hit);
    }
    marks.endings = std::move(endings);

    std::vector<NavigationHit> navigations;
    navigations.reserve(marks.navigations.size());
    for (NavigationHit hit : marks.navigations) {
        if (hit.box < 0) {
            continue;
        }
        hit.box = hit.box == 0 ? 0 : hit.box - 1;
        navigations.push_back(hit);
    }
    marks.navigations = std::move(navigations);
}

// 拍号事件按旧 box 序号记 measure。旧 box 0 的扫描窗就是 header/首格起点，事件仍属新首格
// （measure 等于 first_measure 时保留）；旧 box>=1 与 courtesy 的 measure 都前移一格。
void remap_time_events_after_first_box_drop(std::vector<TimeSigEvent>& time_events,
                                            int first_measure) {
    for (TimeSigEvent& event : time_events) {
        if (event.measure > first_measure) {
            --event.measure;
        }
    }
}

// 旧 box0（header 残格）的印刷号通常不是小节号；但首格弱锚定可能把首小节印在 header
// 右缘的号读进旧 box0。新首格没有号时把它带过去，避免丢首小节号；新首格已有号则保留
// 新首格（锚定到 header 右缘/小节线的号）。
void remap_printed_after_first_box_drop(PrintedChain& printed) {
    if (printed.boxes.empty()) {
        return;
    }
    const BoxPrinted dropped = printed.boxes.front();
    printed.boxes.erase(printed.boxes.begin());
    if (dropped.printed > 0 && !printed.boxes.empty() && printed.boxes.front().printed == 0) {
        printed.boxes.front() = dropped;
    }
}

} // namespace

// 窄首格被 clip_header 丢掉后（boxes 少一格），同步 marks/printed/拍号事件的系统局部索引。
// 返回 true 表示发生了丢格并已重映射；boxes 数量未减（非窄首格）时原样返回 false。
// 无内部头声明：仅本 TU 调用；窄首格单测按本签名前向声明。
bool align_results_after_first_box_drop(std::size_t boxes_before_cut,
                                        const std::vector<common::Rect>& boxes_after_cut,
                                        StructureMarks& marks, PrintedChain& printed,
                                        std::vector<TimeSigEvent>& time_events, int first_measure) {
    if (boxes_before_cut == 0 || boxes_after_cut.size() + 1 != boxes_before_cut) {
        return false;
    }
    remap_marks_after_first_box_drop(marks);
    if (printed.boxes.size() == boxes_before_cut) {
        remap_printed_after_first_box_drop(printed);
    }
    remap_time_events_after_first_box_drop(time_events, first_measure);
    return true;
}

// 懒计算 plan 的小节框（P/S 在处理方法里算，保持 warning 顺序与旧路径一致）。
void ensure_plan_boxes(SystemPlan& plan, SystemRuntime& page, const SkeletonOptions& options,
                       SkeletonResult& result, const SystemHeader& header) {
    if (plan.boxes_ready) {
        return;
    }
    // T14 shared_barlines 在 header 区内可能是谱号/拍号竖笔（Hello 4/4 的竖线）：只保留
    // x > 全系统 header 切线的内部小节线；legacy/空列表仍走旧竖线扫描。
    std::vector<int> shared;
    const std::vector<int>* shared_ptr = nullptr;
    if (!plan.consumed.shared_barlines.empty()) {
        const int header_right = header.max_header_right();
        shared.reserve(plan.consumed.shared_barlines.size());
        for (const int x : plan.consumed.shared_barlines) {
            if (x > header_right) {
                shared.push_back(x);
            }
        }
        shared_ptr = &shared;
    }
    plan.boxes =
        detail::find_measure_boxes_inplace(page.gray, plan.consumed.core, page.content, page.cut,
                                           result.warnings, options.thresholds, shared_ptr);
    // UI 竖线被当小节线切出的窄伪格：并入相邻真小节。M6 起不再按 video_scale 分支：
    // purify 页 UI mask 可用时用 mask 覆盖率/重叠作证据，不可用时回退彩色几何判据；
    // 干净谱面（无 UI mask、无彩色暗像素）自然 no-op。
    sanitize_ui_barline_boxes(page.image, plan.consumed.core, page.cut, plan.boxes, result.warnings,
                              page.mask, page.content);
    plan.boxes_ready = true;
}

// 懒计算印刷号链；行首第一个 >0 号作为该行排序 key（V 收集阶段用）。
void ensure_plan_printed(SystemPlan& plan, const SystemRuntime& page,
                         const SkeletonOptions& options, SkeletonResult& result,
                         const detail::SystemHeader* header) {
    if (plan.printed_ready) {
        return;
    }
    int first_box_content_left = 0;
    if (header != nullptr) {
        for (const detail::RowHeader& row : header->rows) {
            first_box_content_left = std::max(first_box_content_left, row.clef_key_right);
        }
    }
    plan.printed = detail::detect_printed_chain(page.gray, plan.consumed.core, plan.boxes, page.cut,
                                                options.thresholds, first_box_content_left);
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

// 处理一个 system 行：layout/detection/cells/记号映射/header 回填 + T15 目标/轨道解析。
// neighbor_top/neighbor_bottom 是本行在页面上的上下硬边界（排序后不连续时退回 0/页高）。
// T15 目标/轨道硬错误以 E_SKELETON_FAILED 返回（message 以稳定 code 开头）。
common::Result<void> process_system_plan(
    SystemPlan& plan, SystemRuntime& page, int neighbor_top, int neighbor_bottom,
    const SkeletonOptions& options, SkeletonResult& result, std::vector<detail::HeaderRef>& headers,
    std::vector<SignatureGlyph>& mid_measure_glyphs, std::vector<MeasureCropImages>& window_images,
    TargetState& targets, int& system_index, int& measure_index, int& expected_printed) {
    const int page_index = page.page_index;
    const detail::Gray& gray = page.gray;
    const SkeletonThresholds& thresholds = options.thresholds;
    const detail::SystemCore& system = plan.consumed.core;
    ++system_index;
    SystemLayout layout;
    layout.index = system_index;
    layout.page = page_index;
    layout.band = plan.consumed.band;
    layout.deg = system.deg;
    layout.rows = system.rows;
    layout.from_purify = true;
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
                    "system " + std::to_string(system_index) +
                        ": TAB strings=" + std::to_string(system_strings) + " != first system " +
                        std::to_string(result.meta.string_count),
                    layout.band);
    }
    // header 检测先于 boxes：shared_barlines 需按全系统 header 右缘过滤（见 ensure_plan_boxes）。
    const detail::SystemHeader header =
        detail::detect_system_header(gray, system, page.cut, thresholds);
    ensure_plan_boxes(plan, page, options, result, header);
    if (plan.boxes.empty()) {
        if (system.staff_lines.empty()) {
            // TAB-only 系统不猜小节切分：显式报根因，整页 TAB-only 时由 build 的
            // no-measure 分支把该 warning 拼进 Error（不静默失败）。
            add_warning(result, "tab_only_unsupported",
                        "page " + std::to_string(page_index + 1) + " system " +
                            std::to_string(system_index) +
                            ": no staff rows (TAB-only); measure splitting unsupported, "
                            "system skipped",
                        layout.band);
        }
        return common::Result<void>{};
    }
    // T15：目标选择 + 轨道/staff/transpose 解析（就地写入 core.rows；失败硬错误中止）。
    if (auto assigned = detail::assign_system_tracks(plan.consumed.core, header, targets, result,
                                                     system_index, page_index);
        !assigned) {
        return assigned.error();
    }
    // header 逐行证据回填 core.rows，并同步到已 push 的 SystemLayout（含 T15 元数据）。
    detail::apply_row_headers(plan.consumed.core.rows, header);
    result.meta.systems.back().rows = plan.consumed.core.rows;
    detail::StructureMarks marks = detail::detect_structure_marks(
        gray, system, plan.boxes, page.cut, thresholds, system_index);
    ensure_plan_printed(plan, page, options, result, &header);
    for (const SkeletonWarning& warning : header.warnings) {
        result.warnings.push_back(warning);
    }
    for (const SkeletonWarning& warning : marks.warnings) {
        result.warnings.push_back(warning);
    }
    // 系统内拍号变更（小节线后）+ 系统末 courtesy；只记事件，不改下游。
    const int first_measure_index = measure_index + 1;
    std::vector<SkeletonWarning> time_sig_warnings;
    std::vector<TimeSigEvent> time_events =
        detail::detect_time_signature_events(gray, system, plan.boxes, first_measure_index,
                                             page.cut, thresholds, &time_sig_warnings, &header);
    for (const SkeletonWarning& warning : time_sig_warnings) {
        result.warnings.push_back(warning);
    }
    // 单 staff 行整格左移 / 多 staff 行逐行切线；再把 header 逐行结果回填到 layout。
    // 窄首格被 clip_header 丢掉时 boxes 少一格：把上面按旧索引算出的 marks/printed/拍号
    // 事件同步到新索引，再落表/建裁片，避免印刷号/记号/拍号整体错位。
    const std::size_t boxes_before_cut = plan.boxes.size();
    const detail::HeaderCut header_cut = detail::cut_system_header(
        gray, system, header, plan.boxes, page.content, page.cut, thresholds, result);
    detail::align_results_after_first_box_drop(boxes_before_cut, plan.boxes, marks, plan.printed,
                                               time_events, first_measure_index);
    for (TimeSigEvent& event : time_events) {
        event.page = page_index + 1;
        event.system = system_index;
        result.meta.time_sig_events.push_back(event);
    }
    // header 字形（review 用；measure 号由首格回填）与逐小节左缘签名字形（裁切用）。
    const std::vector<SignatureGlyph> header_glyphs = detail::header_signature_glyphs(header);
    const std::vector<std::vector<SignatureGlyph>> box_signatures =
        detail::detect_measure_signature_glyphs(gray, system, plan.boxes, page.cut, thresholds);
    // O1：legacy staff+TAB 的 find_blank_split 线带行并集只依赖系统线位（与格 box 无关），
    // 每系统算一次交给各格复用，避免每格重复全宽 line_ink_spans。
    std::vector<uint8_t> legacy_pair_line_rows;
    const bool legacy_pair = system.rows.size() == 2 && system.rows[0].kind == RowKind::kStaff &&
                             system.rows[1].kind == RowKind::kTab;
    if (legacy_pair && !system.staff_lines.empty() && !system.tab_lines.empty()) {
        legacy_pair_line_rows =
            detail::blank_split_line_rows(gray, page.cut, system.staff_lines, system.tab_lines);
    }
    const detail::CellContext cell{
        gray,
        *page.image.image,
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
        plan.consumed.row_crops.empty() ? nullptr : &plan.consumed.row_crops,
        legacy_pair ? &legacy_pair_line_rows : nullptr,
        page.image.origin_x,
        page.image.origin_y,
        page.content.width,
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
        MeasureCropImages images;
        if (!detail::build_measure_cell(cell, box_index, measure_index, expected_printed, result,
                                        measure, images)) {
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
        window_images.push_back(std::move(images));
    }
    detail::map_system_marks(result, marks, box_global);
    if (!options.training_dump_dir.empty()) {
        int export_content_left = 0;
        for (const detail::RowHeader& row : header.rows) {
            if (row.clef_key_right > export_content_left) {
                export_content_left = row.clef_key_right;
            }
        }
        if (auto exported = detail::export_system_nontab_candidates(
                gray, system, plan.boxes, box_global, marks, page.cut, thresholds, page_index,
                system_index, export_content_left, options.training_dump_dir);
            !exported) {
            return exported.error();
        }
    }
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
    return {};
}

} // namespace aiaomr::skeleton::detail
