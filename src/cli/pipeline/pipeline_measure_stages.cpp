#include "pipeline_stages.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../core/events.hpp"
#include "../core/io.hpp"
#include "measure_cells.hpp"
#include "../review/review_index.hpp"
#include "../review/review_page.hpp"
#include "staff_stage.hpp"
#include "window_review.hpp"
#include "write_stage.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::DumpOptions;
using common::ErrorCode;
using common::Json;

namespace {

// measure.done 与 run.finished 共用同一份摘要，避免手工同步漏字段。
Json measure_summary(const measure::MeasureSummary& counts, bool audit_skipped) {
    return Json{{"cells", counts.cells},          {"columns", counts.columns},
                {"notes", counts.notes},          {"rests", counts.rests},
                {"abstained", counts.abstained},  {"failures", counts.failures},
                {"audit_skipped", audit_skipped}, {"audit_warnings", counts.audit_warnings}};
}

// S 展示投影可用性：系统页需要同页全部系统条 frame 仍在手；零系统页在 review/dump 需要页
// 证据时用保留页图兜底。V 不走这里：行重排 writer 要求每页至少一个 system，见
// review_pages_support_row_relayout。
bool page_projectable(const purify::PurifiedSet& set, std::size_t page_index) {
    const purify::PurifiedPage& page = set.pages[page_index];
    if (page.systems.empty()) {
        return !page.image.empty();
    }
    bool any = false;
    for (const purify::PurifiedSystem& system : set.systems) {
        if (system.system.page != static_cast<int>(page_index)) {
            continue;
        }
        any = true;
        if (system.frame.image.empty()) {
            return false;
        }
    }
    return any;
}

// 窗口内失败阶段：决定收尾时补发哪些 baseline 已完成的事件/产物
// （purify 窗口 dump < skeleton < staff < measure；measure 选项与读取同阶段）。
enum class FatalStage { kNone, kPurify, kSkeleton, kStaff, kMeasureOptions, kMeasure };

int fatal_rank(FatalStage stage) {
    switch (stage) {
    case FatalStage::kPurify:
        return 0;
    case FatalStage::kSkeleton:
        return 1;
    case FatalStage::kStaff:
        return 2;
    case FatalStage::kMeasureOptions:
    case FatalStage::kMeasure:
        return 3;
    case FatalStage::kNone:
        break;
    }
    return 4;
}

bool is_measure_fatal(FatalStage stage) {
    return stage == FatalStage::kMeasureOptions || stage == FatalStage::kMeasure;
}

// 首个（阶段顺序最早的）错误为准：baseline 顺序 purify dump -> skeleton -> staff -> measure。
struct WindowFatal {
    std::optional<common::Error> error;
    FatalStage stage{FatalStage::kNone};

    bool has_value() const {
        return error.has_value();
    }

    void record(const common::Error& value, FatalStage at) {
        if (!error.has_value() || fatal_rank(at) < fatal_rank(stage)) {
            error = value;
            stage = at;
        }
    }
};

// 系统窗口流水线（T3-a）：一个窗口 = 连续 N 个系统条；页可跨窗。review/dump 仍用 purify 保留
// 的页图，按“页闭合”（该页全部系统已消费）分批写出，页号升序、每页一次；--until purify 按页
// 流式处理（不消耗 skeleton 系统窗口）。T3-b 再把页图换成 compose_pages 投影。
struct PageReviewData {
    std::vector<skeleton::MeasureCrop> measures;
    std::vector<measure::MeasureCell> cells;
    std::vector<measure::StaffSymbols> symbols;
    std::vector<measure::StaffRowSymbols> staff_rows;
};

// 窗口化的全类流水线（P/V/S/auto、purify-only 与 skeleton→write）：
// 一个窗口 = context.purified.systems 的连续 N 条（尾窗可短）；页可能跨窗。P/auto→P 流式在
// 每个 purify_append 后 consume(false)，每窗 page dump/skeleton/take_window/staff/measure/review；
// V/S/auto→V/S 批量与 P restack 在 purify 完成后 consume(true)。页闭合后按页序 flush review。
// 事件/失败统一在 finish() 按批处理顺序补发；窗口处理期间保持静默（review 写失败只缓冲）。
// 窗口结束/早退统一释放当前窗口裁片像素（当前实现有 8 处手写清空）。
struct WindowCropReset {
    skeleton::MeasureCropWindow& window;
    ~WindowCropReset() {
        window = skeleton::MeasureCropWindow{};
    }
};

// --until write 且非 target-only 时需要逐 kept 行；process_measure_window 与 collect_page_data
// 共用。
bool needs_write_all_rows(const RunOptions& run) {
    return run.until == "write" && run.write_tracks.mode != WriteTracksMode::kTarget;
}

// 窗口 skeleton 阶段：跨窗口 SkeletonSession、本窗口裁片像素与 skeleton 计时。
class SkeletonWindowStage {
  public:
    explicit SkeletonWindowStage(PipelineContext& context) : context_(context) {}

    bool ensure_session(WindowFatal& fatal) {
        if (session_) {
            return true;
        }
        auto loaded = skeleton::load_options(context_.config);
        if (!loaded) {
            fatal.record(loaded.error(), FatalStage::kSkeleton);
            return false;
        }
        skeleton::SkeletonOptions options = loaded.take();
        const RunOptions& run = context_.run;
        system_sort_printed_ = options.system_sort_printed;
        // staff/tab 子图只在 core/crops/full dump 或 review 需要；eval 仅写 measure crop；
        // 默认运行让 measure 按 box 现裁。
        options.keep_crop_sub_images = dump_staff_tab_images(run) || review_png_full(run);
        options.training_dump_dir = run.training_glyph_dump;
        options.string_count_hint = context_.profiles.front().string_count;
        // 旧 layout_rows 仅作 legacy 冲突提示：有效 row_plan 恰一个 pattern 时给（kDrop 行已被
        // T14 丢弃，只投影 kept 行）；多 pattern 由 T13 按 pattern 匹配，不产生伪 layout_conflict。
        const recognition::ImageProfile& first_profile = context_.profiles.front();
        if (first_profile.row_plan.patterns.size() == 1) {
            for (const common::RowSpec& row : first_profile.row_plan.patterns.front().rows) {
                if (row.disposition == common::RowDisposition::kKeep) {
                    options.layout_rows.push_back(row.kind);
                }
            }
        }
        session_ = std::make_unique<skeleton::SkeletonSession>(options);
        return true;
    }

    bool has_session() const {
        return session_ != nullptr;
    }
    bool system_sort_printed() const {
        return system_sort_printed_;
    }

    common::Result<void> append_window(std::span<const purify::PurifiedSystem> systems) {
        return session_->append_window(systems);
    }
    common::Result<skeleton::MeasureCropWindow> take_window() {
        return session_->take_window();
    }
    common::Result<void> finish() {
        return session_->finish();
    }
    const skeleton::SkeletonResult& result() const {
        return session_->result();
    }
    skeleton::SkeletonResult take_result() {
        return session_->take_result();
    }

    skeleton::MeasureCropWindow& window() {
        return window_;
    }
    void add_ms(double ms) {
        skeleton_ms_ += ms;
    }
    double skeleton_ms() const {
        return skeleton_ms_;
    }

  private:
    PipelineContext& context_;
    std::unique_ptr<skeleton::SkeletonSession> session_;
    skeleton::MeasureCropWindow window_; // 当前窗口裁片（窗口结束释放）
    bool system_sort_printed_{false};    // skeleton 整批排序需一次传入全部系统条
    double skeleton_ms_{0.0};
};

// 窗口 staff 阶段：staff 读取、整曲符号/行数据与计时累加。
class StaffWindowStage {
  public:
    bool read_window(PipelineContext& context, const skeleton::ScoreMeta& meta,
                     const skeleton::MeasureCropWindow& window, bool collect_review_rows,
                     WindowFatal& fatal) {
        const auto started = std::chrono::steady_clock::now();
        StaffStageResult stage = read_staff_stage(meta, window);
        staff_ms_ += elapsed_ms(started);
        if (stage.error.has_value()) {
            fatal.record(*stage.error, FatalStage::kStaff);
            return false;
        }
        context.staff_symbols.insert(context.staff_symbols.end(),
                                     std::make_move_iterator(stage.symbols.begin()),
                                     std::make_move_iterator(stage.symbols.end()));
        cell_ms_.insert(cell_ms_.end(), stage.cell_ms.begin(), stage.cell_ms.end());
        if (collect_review_rows) {
            for (measure::StaffRowSymbols& row : stage.rows) {
                review_rows_.push_back(std::move(row));
            }
        }
        return true;
    }

    const std::vector<double>& cell_ms() const {
        return cell_ms_;
    }
    const std::vector<measure::StaffRowSymbols>& review_rows() const {
        return review_rows_;
    }
    double staff_ms() const {
        return staff_ms_;
    }

  private:
    std::vector<double> cell_ms_; // 整曲累加（staff.done.cells_ms）
    std::vector<measure::StaffRowSymbols> review_rows_;
    double staff_ms_{0.0};
};

// 窗口 measure 阶段：选项、整曲 cells/行数据与计时累加。
class MeasureWindowStage {
  public:
    bool read_window(PipelineContext& context, const skeleton::ScoreMeta& meta,
                     const skeleton::MeasureCropWindow& window,
                     std::span<const measure::StaffSymbols> window_symbols, WindowFatal& fatal) {
        if (!ensure_options(context, fatal)) {
            return false;
        }
        const auto started = std::chrono::steady_clock::now();
        auto cells_result = read_measure_stage_cells(meta, window, *cells_options_, window_symbols);
        measure_ms_ += elapsed_ms(started);
        if (!cells_result) {
            fatal.record(cells_result.error(), FatalStage::kMeasure);
            return false;
        }
        measure::MeasureResult window_cells = cells_result.take();
        result_.cells.insert(result_.cells.end(),
                             std::make_move_iterator(window_cells.cells.begin()),
                             std::make_move_iterator(window_cells.cells.end()));
        const RunOptions& run = context.run;
        // 逐 kept 行：--until write 全轨写出或 review 多行系统需要；旧口径只在这里读。
        const bool write_all_rows = needs_write_all_rows(run);
        const bool review_all_rows = run.review && has_multiple_staff_rows(window.measures);
        if (write_all_rows || review_all_rows) {
            const std::vector<measure::MeasureCellInput> inputs =
                measure_cell_inputs(window.measures);
            auto rows_stage = measure::read_measure_rows(
                meta, window, inputs, measure::StaffSymbolOptions{}, rest_options_.value());
            if (!rows_stage) {
                fatal.record(rows_stage.error(), FatalStage::kMeasure);
                return false;
            }
            measure::StaffRowsReadResult rows = rows_stage.take();
            report_cell_failures(rows.failures);
            if (write_all_rows) {
                context.staff_rows.insert(context.staff_rows.end(),
                                          std::make_move_iterator(rows.rows.begin()),
                                          std::make_move_iterator(rows.rows.end()));
            } else {
                for (measure::StaffRowSymbols& row : rows.rows) {
                    review_rows_.push_back(std::move(row));
                }
            }
        }
        return true;
    }

    const measure::MeasureResult& result() const {
        return result_;
    }
    const std::vector<measure::StaffRowSymbols>& review_rows() const {
        return review_rows_;
    }
    double measure_ms() const {
        return measure_ms_;
    }

  private:
    bool ensure_options(PipelineContext& context, WindowFatal& fatal) {
        if (cells_options_.has_value()) {
            return true;
        }
        auto measure_options_result = measure::load_options(context.config);
        if (!measure_options_result) {
            fatal.record(measure_options_result.error(), FatalStage::kMeasureOptions);
            return false;
        }
        auto rest_options_result = measure::load_rest_options(context.config);
        if (!rest_options_result) {
            fatal.record(rest_options_result.error(), FatalStage::kMeasureOptions);
            return false;
        }
        rest_options_ = rest_options_result.take();
        measure::MeasureCellsOptions cells_options;
        cells_options.read = measure_options_result.take();
        cells_options.rests = rest_options_.value();
        // 残差墨迹覆盖审计（运行时自检）：只报告，不参与识别；供 dump/review/assessment 观测。
        cells_options.audit = measure::AuditOptions{};
        cells_options.run_audit = context.run.dump || context.run.review;
        cells_options.training_dump_dir = context.run.training_glyph_dump;
        cells_options_ = std::move(cells_options);
        return true;
    }

    std::optional<measure::MeasureCellsOptions> cells_options_;
    std::optional<measure::RestOptions> rest_options_;
    measure::MeasureResult result_; // 整曲累加（按窗口序，全局 index）
    std::vector<measure::StaffRowSymbols> review_rows_;
    double measure_ms_{0.0};
};

// 窗口 purify 页阶段：按页投影/dump/review、像素释放与页输出计时。
class PurifyPageStage {
  public:
    explicit PurifyPageStage(PipelineContext& context) : context_(context) {}

    // --until purify / --dump-level full 的页输出：页完整即可写，不依赖系统窗口；T3-b 起
    // 整页图由 compose_pages 按需投影（同页全部系统条），再走现有 dump_window/review。
    void process_purify_pages(WindowReviewCoordinator& review, WindowFatal& fatal,
                              std::vector<uint8_t>& page_review_flushed) {
        const RunOptions& run = context_.run;
        const bool dump_pages = run.dump && dump_page_images(run);
        const bool purify_review = run.review && review_stage_is_final(run, ReviewStage::kPurify);
        const std::size_t page_count = context_.purified.pages.size();
        if (!dump_pages && !purify_review) {
            next_display_page_ = page_count;
            return;
        }
        while (next_display_page_ < page_count) {
            const std::size_t position = next_display_page_;
            const bool want_review =
                purify_review && (!review_minimal(run) || position == 0) && !review.failed();
            if (!dump_pages && !want_review) {
                if (purify_review) {
                    page_review_flushed[position] = true;
                }
                next_display_page_ = position + 1;
                continue;
            }
            auto projected =
                project_page(static_cast<int>(position), dump_pages && needs_page_mask(run));
            if (!projected) {
                if (dump_pages) {
                    fatal.record(projected.error(), FatalStage::kPurify);
                    return;
                }
                review.fail(ReviewStage::kPurify, projected.error().message);
                page_review_flushed[position] = true;
                next_display_page_ = position + 1;
                continue;
            }
            purify::PurifiedPage& page = projected.value();
            if (dump_pages) {
                const auto started = std::chrono::steady_clock::now();
                const std::span<const purify::PurifiedPage> one(&page, 1);
                if (auto dumped =
                        purify::dump_window(one, window_report(),
                                            DumpOptions{context_.dump_root / "purify", true, true},
                                            wrote_any_purify_page_);
                    !dumped) {
                    fatal.record(dumped.error(), FatalStage::kPurify);
                    return;
                }
                window_dump_ms_ += elapsed_ms(started);
                wrote_any_purify_page_ = true;
            }
            if (want_review) {
                ReviewWindow view;
                view.pages = std::span<const purify::PurifiedPage>(&page, 1);
                view.report = &context_.purified.report;
                view.meta = nullptr;
                view.allow_row_relayout = false;
                review.run_final(ReviewStage::kPurify, view, page.index);
            }
            if (purify_review) {
                page_review_flushed[position] = true;
            }
            next_display_page_ = position + 1;
        }
    }

    // 释放已不再需要的像素：页图（T3-b 起由 compose_pages 按需重建，系统页可清；零系统页
    // 兜底图留到 review 写出）、mask（仅 --dump 保留到收尾 annotations）、已消费系统条 frame
    // （review 仍需的页保留到页闭合）。purify_only=true 时不再有 skeleton，全部 frame 可清。
    void release_pixels(const WindowReviewCoordinator& review,
                        const std::vector<uint8_t>& page_review_flushed, int consumed_systems,
                        bool purify_only) {
        const RunOptions& run = context_.run;
        const bool keep_mask = needs_page_mask(run);
        for (std::size_t page = 0; page < context_.purified.pages.size(); ++page) {
            purify::PurifiedPage& entry = context_.purified.pages[page];
            if (!entry.systems.empty() ||
                !keep_zero_system_image(review, page_review_flushed, static_cast<int>(page))) {
                entry.image = common::Image{};
            }
            if (!keep_mask) {
                entry.mask = purify::Mask{};
            }
        }
        release_frames_through(review, page_review_flushed,
                               purify_only ? context_.purified.systems.size()
                                           : static_cast<std::size_t>(consumed_systems));
    }

    // 释放下标 < limit 的已处理系统条像素；review 仍需投影的页保留到页闭合。
    void release_frames_through(const WindowReviewCoordinator& review,
                                const std::vector<uint8_t>& page_review_flushed,
                                std::size_t limit) {
        const std::size_t bound = std::min(limit, context_.purified.systems.size());
        for (std::size_t index = 0; index < bound; ++index) {
            purify::PurifiedSystem& system = context_.purified.systems[index];
            if (!page_needs_review_frames(review, page_review_flushed, system.system.page)) {
                system.frame.image = common::Image{};
                system.frame.mask = purify::Mask{};
            }
        }
    }

    common::Result<std::vector<purify::PurifiedPage>>
    project_pages(std::span<const int> page_indices, bool with_mask) const {
        std::vector<purify::PurifiedPage> projected;
        projected.reserve(page_indices.size());
        for (const int page_index : page_indices) {
            auto page = project_page(page_index, with_mask);
            if (!page) {
                return page.error();
            }
            projected.push_back(std::move(page.value()));
        }
        return projected;
    }

    // 最终 metadata purify dump：annotations.json（metadata+mask 覆盖写）/
    // systems.json/stitch_assembly.json + report.json。页 PNG 已按页写出。
    common::Result<void> dump_purify_outputs() const {
        const fs::path stage = context_.dump_root / "purify";
        if (auto written = purify::dump(context_.purified, DumpOptions{stage, false, true});
            !written) {
            return written;
        }
        const auto written =
            write_text_file(stage / "report.json",
                            common::write_json_string(purify::to_json(context_.purified)) + "\n");
        if (!written) {
            return written.error();
        }
        return {};
    }

    double window_dump_ms() const {
        return window_dump_ms_;
    }
    void add_dump_ms(double ms) {
        window_dump_ms_ += ms;
    }

  private:
    // 窗口期传给 purify::dump_window 的 report：页 PNG 页脚用整曲 input_frames/dropped_frames。
    // P 流式在净化循环内写页 PNG 时 report 还是前缀计数，而 P 流式路径每帧恰好追加一页且不
    // 丢帧（restack 在 purify_finish 后也已最终）→ 整曲值 = image_paths.size() / 0。V/S 批量
    // 净化已完成，report 已是最终值。
    purify::PurifyReport window_report() const {
        purify::PurifyReport report = context_.purified.report;
        if (report.cls == purify::PurifyClass::kP) {
            report.input_frames = static_cast<int>(context_.image_paths.size());
            report.dropped_frames = 0;
        }
        return report;
    }

    // 展示投影一页：整曲 PurifiedSet 的同页全部系统条 -> 整页（复用 purify::compose_pages）。
    // 零系统页在 T3 暂用保留页图兜底；缺图/缺条/覆盖不全显式报错（不补白页）。
    common::Result<purify::PurifiedPage> project_page(int page_index, bool with_mask) const {
        if (page_index < 0 ||
            static_cast<std::size_t>(page_index) >= context_.purified.pages.size()) {
            return common::make_error(ErrorCode::kPurifyFailed,
                                      "compose_pages: page index out of range");
        }
        const purify::PurifiedPage& metadata =
            context_.purified.pages[static_cast<std::size_t>(page_index)];
        if (metadata.systems.empty()) {
            if (metadata.image.empty()) {
                return common::make_error(ErrorCode::kPurifyFailed, "page " +
                                                                        std::to_string(page_index) +
                                                                        " has no system frames");
            }
            return metadata;
        }
        const int index = page_index;
        auto projected =
            purify::compose_pages(context_.purified, std::span<const int>(&index, 1), with_mask);
        if (!projected) {
            return projected.error();
        }
        if (projected.value().size() != 1) {
            return common::make_error(ErrorCode::kPurifyFailed,
                                      "compose_pages: unexpected page count");
        }
        return std::move(projected.value().front());
    }

    // review 仍可能需要该页系统条：整曲页升序关闭前保留同页全部 frame（minimal 只第 1 页）。
    bool page_needs_review_frames(const WindowReviewCoordinator& review,
                                  const std::vector<uint8_t>& page_review_flushed, int page) const {
        const RunOptions& run = context_.run;
        if (!run.review || run.until == "purify" || review.failed()) {
            return false;
        }
        if (page < 0 || static_cast<std::size_t>(page) >= page_review_flushed.size()) {
            return false;
        }
        if (review_minimal(run)) {
            return page == 0 && page_review_flushed[0] == 0;
        }
        return page_review_flushed[static_cast<std::size_t>(page)] == 0;
    }

    // 零系统页兜底图（T3 暂时保留；T4 需 T1/T4 定夺）。只在 review 目标页未写出前保留。
    bool keep_zero_system_image(const WindowReviewCoordinator& review,
                                const std::vector<uint8_t>& page_review_flushed, int page) const {
        const RunOptions& run = context_.run;
        if (context_.purified.pages[static_cast<std::size_t>(page)].systems.empty() == false ||
            !run.review || run.until == "purify" || review.failed()) {
            return false;
        }
        if (review_minimal(run)) {
            return page == 0 && page_review_flushed[0] == 0;
        }
        return page_review_flushed[static_cast<std::size_t>(page)] == 0;
    }

    PipelineContext& context_;
    std::size_t next_display_page_{0};
    bool wrote_any_purify_page_{false};
    double window_dump_ms_{0.0}; // 仅窗口 dump 写盘（purify 页 PNG + skeleton 裁片 PNG）；
                                 // review 渲染只进 review_stats
};

class WindowPipeline {
  public:
    explicit WindowPipeline(PipelineContext& context)
        : context_(context), review_(context), pages_(context), skeleton_(context) {}

    // V full review：增量行重排 writer；调用方已做预检（所有页有图且有 systems）。
    void enable_row_relayout_writer(ReviewStage stage) {
        review_.enable_row_relayout(stage);
    }

    // V/S full review 预检失败：整曲作为单窗口、allow_row_relayout=true 走旧整批口径。
    void enable_single_window_batch() {
        single_window_batch_ = true;
    }

    // 净化进度：P 流式每页 append 后（final_page=最后输入）或批量/restack 收尾后调用。
    // 系统窗口按整页系统组原子切分：同页全部系统条必须在同一窗口（T2 页级 flatten/cut），
    // 从 consumed_systems_ 起逐页累加，达到/超过 window_systems 后在页边界收窗；窗口可
    // 超过 N 条直到本页结束（N 是目标下限，不是硬上限）。
    void consume(bool final_page) {
        const RunOptions& run = context_.run;
        const std::size_t page_count = context_.purified.pages.size();
        page_review_flushed_.resize(page_count, false);
        sync_page_system_ends();
        pages_.process_purify_pages(review_, fatal_, page_review_flushed_);
        // 页级展示投影/页 PNG 写完后，有系统条的页不再需要整页图；零系统页的兜底图按
        // keep_zero_system_image/review 页闭合保留。提前到窗口处理前释放，避免当前页整页
        // RGB 与系统条/裁片同时在手。系统条帧不在这里释放（本轮尚未消费）。
        pages_.release_pixels(review_, page_review_flushed_, consumed_systems_, false);
        if (run.until == "purify") {
            pages_.release_pixels(review_, page_review_flushed_, consumed_systems_, true);
            return;
        }
        if (fatal_.has_value() && fatal_.stage == FatalStage::kPurify) {
            pages_.release_pixels(review_, page_review_flushed_, consumed_systems_, false);
            return;
        }
        const std::size_t total = context_.purified.systems.size();
        if (single_window_batch_) {
            if (!final_page || static_cast<std::size_t>(consumed_systems_) >= total) {
                return;
            }
            const std::size_t start = static_cast<std::size_t>(consumed_systems_);
            consumed_systems_ = static_cast<int>(total);
            process_window(
                std::span<const purify::PurifiedSystem>(context_.purified.systems).subspan(start),
                true, start);
            pages_.release_pixels(review_, page_review_flushed_, consumed_systems_, false);
            return;
        }
        const std::size_t target =
            static_cast<std::size_t>(std::max(1, run.window_systems));
        while (static_cast<std::size_t>(consumed_systems_) < total) {
            const std::size_t start = static_cast<std::size_t>(consumed_systems_);
            std::size_t end = start;
            while (end < total) {
                const int page = context_.purified.systems[end].system.page;
                if (page < 0 || static_cast<std::size_t>(page) >= page_system_end_.size()) {
                    break;
                }
                const int page_end = page_system_end_[static_cast<std::size_t>(page)];
                if (page_end <= static_cast<int>(end)) {
                    break;
                }
                end = static_cast<std::size_t>(page_end);
                if (end - start >= target) {
                    break;
                }
            }
            if (end == start) {
                break;
            }
            // 非尾窗：不足 target 时等更多整页（P 流式）；尾窗 final 处理剩余整页。
            if (!final_page && end - start < target) {
                break;
            }
            consumed_systems_ = static_cast<int>(end);
            process_window(std::span<const purify::PurifiedSystem>(context_.purified.systems)
                               .subspan(start, end - start),
                           false, start);
        }
        pages_.release_pixels(review_, page_review_flushed_, consumed_systems_, false);
    }

    // 收尾：purify-only（until==purify）或评分路径（skeleton→write）。
    int finish() {
        if (context_.run.until == "purify") {
            return finish_purify_only();
        }
        if (auto exit_code = finish_skeleton_stage()) {
            return *exit_code;
        }
        if (auto exit_code = finish_staff_stage()) {
            return *exit_code;
        }
        return finish_measure_stage();
    }

    // skeleton 阶段收尾；返回 nullopt 表示继续 staff。
    std::optional<int> finish_skeleton_stage() {
        const RunOptions& run = context_.run;
        const std::string& until = run.until;
        if (fatal_.has_value() && fatal_.stage == FatalStage::kPurify) {
            // 净化页 dump 失败：baseline 在 skeleton 之前失败（不 emit skeleton.started）。
            return fail(*fatal_.error, run.json);
        }
        if (run.dump || run.review) {
            context_.timings.add("dump", pages_.window_dump_ms());
        }
        // 收尾 metadata purify dump：页 PNG 已按页写出；这里用 metadata+mask 覆盖 annotations.json
        // 并写 systems.json/stitch_assembly.json，另写 report.json。
        if (run.dump) {
            ScopedTimer dump_timer(context_.timings, "dump");
            if (auto written = pages_.dump_purify_outputs(); !written) {
                return fail(written.error(), run.json);
            }
        }
        emit_event(run.json, "skeleton.started", Json{{"pages", context_.purified.pages.size()}});
        if (fatal_.has_value() && fatal_.stage == FatalStage::kSkeleton) {
            return fail(*fatal_.error, run.json);
        }
        if (!skeleton_.has_session()) {
            return fail(common::make_error(ErrorCode::kSkeletonFailed,
                                           "skeleton: purified set has no pages"),
                        run.json);
        }
        {
            const auto started = std::chrono::steady_clock::now();
            auto finished = skeleton_.finish();
            skeleton_.add_ms(elapsed_ms(started));
            if (!finished) {
                return fail(finished.error(), run.json);
            }
            context_.skeleton = skeleton_.take_result();
        }
        context_.timings.add("skeleton", skeleton_.skeleton_ms());
        const skeleton::SkeletonResult& skeleton = context_.skeleton.value();
        // 整曲 skeleton JSON（裁片 PNG 已在窗口内写；review 也已按页写出）。staff/measure 失败时
        // baseline 的 skeleton 阶段已完成，这里同样写出并在下面发出 skeleton.done 后再报错。
        if (run.dump || run.review) {
            ScopedTimer dump_timer(context_.timings, "dump");
            if (auto written =
                    dump_layer_both(context_, "skeleton", false,
                                    [&](const DumpOptions& options, bool) -> common::Result<void> {
                                        return skeleton::dump(skeleton, options);
                                    });
                !written) {
                return fail(written.error(), run.json);
            }
        }
        finish_review_stage(ReviewStage::kSkeleton, "skeleton");
        int expanded_measures = 0;
        int printed_read = 0;
        for (const skeleton::MeasureCrop& measure : skeleton.measures) {
            expanded_measures += measure.multi_rest_count > 0 ? measure.multi_rest_count : 1;
            if (measure.printed > 0) {
                ++printed_read;
            }
        }
        emit_event(run.json, "skeleton.done",
                   Json{{"systems", skeleton.meta.systems.size()},
                        {"cells", skeleton.measures.size()},
                        {"expanded_measures", expanded_measures},
                        {"printed_read", printed_read},
                        {"warnings", skeleton.warnings.size()}});
        if (fatal_.has_value() && fatal_.stage == FatalStage::kStaff) {
            // baseline：skeleton 阶段完成后在 staff 阶段失败（无 staff.done）。
            review_.flush_failures("staff");
            review_.flush_failures("measure");
            return fail(*fatal_.error, run.json);
        }
        if (until == "skeleton") {
            const int exit_code =
                finish_event(context_, Json{{"song", context_.song},
                                            {"until", "skeleton"},
                                            {"systems", skeleton.meta.systems.size()},
                                            {"cells", skeleton.measures.size()},
                                            {"expanded_measures", expanded_measures}});
            if (!run.json) {
                std::cout << "skeleton: systems=" << skeleton.meta.systems.size()
                          << " cells=" << skeleton.measures.size()
                          << " expanded=" << expanded_measures
                          << " warnings=" << skeleton.warnings.size() << "\n";
            }
            return exit_code;
        }
        return std::nullopt;
    }

    // staff 阶段收尾；返回 nullopt 表示继续 measure。
    std::optional<int> finish_staff_stage() {
        const RunOptions& run = context_.run;
        const std::string& until = run.until;
        const skeleton::SkeletonResult& skeleton = context_.skeleton.value();
        // staff：整曲汇总 + staff.json + review index + staff.done。
        context_.timings.add("staff", staff_.staff_ms());
        if (run.dump || run.review) {
            ScopedTimer dump_timer(context_.timings, "dump");
            if (auto written =
                    dump_layer_both(context_, "staff", false,
                                    [&](const DumpOptions& options, bool) -> common::Result<void> {
                                        return measure::dump_staff(context_.staff_symbols, options);
                                    });
                !written) {
                return fail(written.error(), run.json);
            }
        }
        finish_review_stage(ReviewStage::kStaff, "staff");
        {
            const StaffAggregate staff = aggregate_staff(context_.staff_symbols);
            const auto tenth = [](double value) { return std::lround(value * 10.0) / 10.0; };
            emit_event(
                run.json, "staff.done",
                Json{{"cells", context_.staff_symbols.size()},
                     {"noteheads", staff.noteheads},
                     {"stems", staff.stems},
                     {"beams", staff.beams},
                     {"flags", staff.flags},
                     {"timings_ms",
                      Json{{"preprocess", tenth(staff.timings.preprocess)},
                           {"prefilter", tenth(staff.timings.prefilter)},
                           {"template_solid", tenth(staff.timings.template_solid)},
                           {"template_hollow_small", tenth(staff.timings.template_hollow_small)},
                           {"template_hollow_large", tenth(staff.timings.template_hollow_large)},
                           {"candidates", tenth(staff.timings.candidates)},
                           {"postprocess", tenth(staff.timings.postprocess)},
                           {"stems", tenth(staff.timings.stems)},
                           {"beams", tenth(staff.timings.beams)},
                           {"flags", tenth(staff.timings.flags)},
                           {"accidentals", tenth(staff.timings.accidentals)},
                           {"dots", tenth(staff.timings.dots)},
                           {"connectors", tenth(staff.timings.connectors)}}},
                     {"counts", Json{{"thresholded", staff.counts.thresholded},
                                     {"local_max", staff.counts.local_max},
                                     {"verified", staff.counts.verified},
                                     {"hollow_checked", staff.counts.hollow_checked}}},
                     {"cells_ms", to_json(summarize(staff_.cell_ms()))}});
        }
        if (fatal_.has_value()) {
            // measure 选项/读取失败：baseline 在 staff.done 之后失败；选项加载失败不发
            // measure.started（baseline 先 load_options 再 emit），读取失败已发 measure.started。
            review_.flush_failures("measure");
            if (fatal_.stage == FatalStage::kMeasure) {
                emit_event(run.json, "measure.started", Json{{"cells", skeleton.measures.size()}});
            }
            return fail(*fatal_.error, run.json);
        }
        if (until == "staff") {
            const int exit_code =
                finish_event(context_, Json{{"song", context_.song}, {"until", "staff"}});
            if (!run.json) {
                std::cout << "staff: cells=" << context_.staff_symbols.size() << "\n";
            }
            return exit_code;
        }
        return std::nullopt;
    }

    int finish_measure_stage() {
        const RunOptions& run = context_.run;
        const std::string& until = run.until;
        const skeleton::SkeletonResult& skeleton = context_.skeleton.value();
        // measure：整曲摘要 + dump + review index + measure.done；--until write 继续写谱。
        context_.timings.add("measure", measure_.measure_ms());
        double rests_total_ms = 0.0;
        double audit_total_ms = 0.0;
        std::vector<double> cell_ms;
        cell_ms.reserve(measure_.result().cells.size());
        for (const measure::MeasureCell& cell : measure_.result().cells) {
            rests_total_ms += cell.rests_ms;
            audit_total_ms += cell.audit_ms;
            if (cell.read_attempted) {
                cell_ms.push_back(cell.read_ms);
            }
        }
        context_.timings.add("measure_rests_sum", rests_total_ms);
        context_.timings.add("measure_audit_sum", audit_total_ms);
        emit_event(run.json, "measure.started", Json{{"cells", skeleton.measures.size()}});
        // A2 汇总单源：成功产出 TAB 数据的格数=0 即旧“没有任何格可读”（失败占位不算成功格）。
        const measure::MeasureSummary counts = measure::summarize(measure_.result());
        if (counts.cells == 0) {
            std::string message = "measure: no measure could be read";
            const common::Json failures = measure::cell_failures_json(measure_.result());
            if (!failures.empty()) {
                message += " (" + std::to_string(failures.size()) + " cell failure(s):";
                for (const common::Json& item : failures) {
                    message += " cell " + std::to_string(item.at("index").get<int>()) + " [" +
                               item.at("stage").get<std::string>() +
                               "]: " + item.at("code").get<std::string>() + ": " +
                               item.at("message").get<std::string>() + ";";
                }
                message += ")";
            }
            return fail(common::make_error(ErrorCode::kMeasureFailed, std::move(message)),
                        run.json);
        }
        if (run.dump || run.review) {
            ScopedTimer dump_timer(context_.timings, "dump");
            if (auto written = dump_layer_both(
                    context_, "measure", false,
                    [&](const DumpOptions& options, bool is_review) -> common::Result<void> {
                        if (auto dumped = measure::dump(measure_.result(), options); !dumped) {
                            return dumped;
                        }
                        if (auto dumped =
                                measure::dump_rests(measure_.result(), options, "with_templates");
                            !dumped) {
                            return dumped;
                        }
                        // audit 只进 dump 目录；review 侧历来不写 audit.json。
                        if (!is_review) {
                            if (auto dumped = measure::dump_audits(measure_.result(), options);
                                !dumped) {
                                return dumped;
                            }
                        }
                        return {};
                    });
                !written) {
                return fail(written.error(), run.json);
            }
        }
        finish_review_stage(ReviewStage::kMeasure, "measure");
        const bool audit_skipped = !(run.dump || run.review);
        Json summary = measure_summary(counts, audit_skipped);
        common::Json failures = measure::cell_failures_json(measure_.result());
        if (!failures.empty()) {
            summary["cell_failures"] = std::move(failures);
        }
        emit_event(run.json, "measure.done", summary);
        if (until == "write") {
            return run_write_stage(context_, measure_.result());
        }
        Json finished = summary;
        finished["song"] = context_.song;
        finished["until"] = "measure";
        finished["measure_cell_ms"] = to_json(summarize(cell_ms));
        const int exit_code = finish_event(context_, std::move(finished));
        if (!run.json) {
            std::cout << "measure: cells=" << counts.cells << " columns=" << counts.columns
                      << " notes=" << counts.notes << " rests=" << counts.rests
                      << " abstained=" << counts.abstained << " failures=" << counts.failures
                      << "\n";
        }
        return exit_code;
    }

  private:
    // --until purify：最终 metadata purify dump/report + review（purify 终审）+ index +
    // finish_event {song,pages,until:purify} + human 行（与旧路径一致；无 skeleton 事件）。
    // 页 PNG/页 review 已在 process_purify_pages 按页写出。
    int finish_purify_only() {
        const RunOptions& run = context_.run;
        if (fatal_.has_value()) {
            // 净化页 dump 失败：purify.done 已发（baseline 在 purify dump 失败时同样如此）。
            return fail(*fatal_.error, run.json);
        }
        if (run.dump || run.review) {
            context_.timings.add("dump", pages_.window_dump_ms());
        }
        if (run.dump) {
            ScopedTimer dump_timer(context_.timings, "dump");
            if (auto written = pages_.dump_purify_outputs(); !written) {
                return fail(written.error(), run.json);
            }
        }
        finish_review_stage(ReviewStage::kPurify, "purify", false);
        const int exit_code = finish_event(context_, Json{{"song", context_.song},
                                                          {"pages", context_.purified.pages.size()},
                                                          {"until", "purify"}});
        if (!run.json) {
            std::cout << "run: song=" << context_.song
                      << " pages=" << context_.purified.pages.size()
                      << " warnings=" << context_.purified.report.warnings.size() << "\n";
        }
        return exit_code;
    }

    // 阶段 review 收尾：增量行重排 writer、缓冲失败 flush、终审阶段更新 index。
    void finish_review_stage(ReviewStage stage, const char* name, bool row_relayout = true) {
        if (row_relayout) {
            review_.finish_row_relayout();
        }
        review_.flush_failures(name);
        const RunOptions& run = context_.run;
        if (run.review && review_stage_is_final(run, stage) && !review_.failed()) {
            if (auto indexed =
                    update_review_index(context_.review_index_root, run, context_.song,
                                        context_.review_instrument(), review_stages_through(stage));
                !indexed) {
                record_review_failure(context_, name, "index", indexed.error().message);
            }
        }
    }

    // 首个（阶段顺序最早的）错误为准：baseline 顺序 purify dump -> skeleton -> staff -> measure。
    void fail_window(const common::Error& error, FatalStage stage) {
        fatal_.record(error, stage);
    }

    void sync_page_system_ends() {
        page_system_end_.assign(context_.purified.pages.size(), -1);
        for (std::size_t index = 0; index < context_.purified.systems.size(); ++index) {
            const int page = context_.purified.systems[index].system.page;
            if (page >= 0 && static_cast<std::size_t>(page) < page_system_end_.size()) {
                page_system_end_[static_cast<std::size_t>(page)] = static_cast<int>(index) + 1;
            }
        }
    }

    bool page_closed(int page) const {
        if (page < 0 || static_cast<std::size_t>(page) >= context_.purified.pages.size()) {
            return false;
        }
        if (context_.purified.pages[static_cast<std::size_t>(page)].systems.empty()) {
            return true;
        }
        return page_system_end_[static_cast<std::size_t>(page)] >= 0 &&
               page_system_end_[static_cast<std::size_t>(page)] <= consumed_systems_;
    }

    PageReviewData collect_page_data(ReviewStage stage,
                                     std::span<const int> pages) const {
        PageReviewData data;
        std::vector<uint8_t> selected(context_.purified.pages.size(), 0);
        for (const int page : pages) {
            if (page >= 0 && static_cast<std::size_t>(page) < selected.size()) {
                selected[static_cast<std::size_t>(page)] = 1;
            }
        }
        std::set<int> measure_indices;
        if (skeleton_.has_session()) {
            for (const skeleton::MeasureCrop& crop : skeleton_.result().measures) {
                if (crop.page >= 0 && static_cast<std::size_t>(crop.page) < selected.size() &&
                    selected[static_cast<std::size_t>(crop.page)] != 0) {
                    data.measures.push_back(crop);
                    measure_indices.insert(crop.index);
                }
            }
        }
        for (const measure::MeasureCell& cell : measure_.result().cells) {
            if (measure_indices.count(cell.index()) != 0) {
                data.cells.push_back(cell);
            }
        }
        for (const measure::StaffSymbols& symbols : context_.staff_symbols) {
            if (measure_indices.count(symbols.index) != 0) {
                data.symbols.push_back(symbols);
            }
        }
        const std::vector<measure::StaffRowSymbols>* rows = nullptr;
        if (stage == ReviewStage::kStaff) {
            rows = &staff_.review_rows();
        } else if (stage == ReviewStage::kMeasure) {
            const RunOptions& run = context_.run;
            const bool write_all_rows = needs_write_all_rows(run);
            rows = write_all_rows ? &context_.staff_rows : &measure_.review_rows();
        }
        if (rows != nullptr) {
            for (const measure::StaffRowSymbols& row : *rows) {
                if (measure_indices.count(row.index) != 0) {
                    data.staff_rows.push_back(row);
                }
            }
        }
        return data;
    }

    // 页闭合后写 review：只写虚拟页号从 next_review_page_ 起连续的闭合页（页升序、每页一次）。
    // minimal 只写第 1 页；失败后不写后续页（仍推进状态）；整页图由 compose_pages 按需投影。
    void flush_review(ReviewStage stage, bool allow_row_relayout) {
        const RunOptions& run = context_.run;
        if (!run.review || review_final_stage(run) != stage) {
            return;
        }
        const bool minimal = review_minimal(run);
        std::vector<int> pages;
        if (minimal) {
            if (next_review_page_ != 0 || !page_closed(0) || page_review_flushed_[0]) {
                return;
            }
            pages.push_back(0);
        } else {
            int page = next_review_page_;
            while (page < static_cast<int>(context_.purified.pages.size()) && page_closed(page)) {
                pages.push_back(page);
                ++page;
            }
            if (pages.empty()) {
                return;
            }
        }
        std::vector<purify::PurifiedPage> projected_pages;
        if (!review_.failed()) {
            auto projected = pages_.project_pages(pages, false);
            if (!projected) {
                review_.fail(stage, projected.error().message);
            } else {
                projected_pages = projected.take();
                const PageReviewData data = collect_page_data(stage, pages);
                ReviewWindow view;
                view.pages = projected_pages;
                view.report = &context_.purified.report;
                view.meta = skeleton_.has_session() ? &skeleton_.result().meta : nullptr;
                view.measures = data.measures;
                view.cells = data.cells;
                view.symbols = data.symbols;
                view.staff_rows = data.staff_rows;
                view.allow_row_relayout = allow_row_relayout;
                review_.run_final(stage, view, pages.front());
            }
        }
        for (const int page : pages) {
            if (page >= 0 && static_cast<std::size_t>(page) < page_review_flushed_.size()) {
                page_review_flushed_[static_cast<std::size_t>(page)] = true;
            }
        }
        next_review_page_ = pages.back() + 1;
        pages_.release_pixels(review_, page_review_flushed_, consumed_systems_, false);
    }

    // 处理一个系统窗口：skeleton 追加/取裁片 -> dump crops -> 终审 review（页闭合）-> staff ->
    // measure -> 终审 review（页闭合）。每阶段/错误语义与旧页窗口流水线一致。
    void process_window(std::span<const purify::PurifiedSystem> systems, bool allow_row_relayout,
                        std::size_t systems_begin) {
        if (systems.empty()) {
            return;
        }
        WindowCropReset reset{skeleton_.window()};
        const RunOptions& run = context_.run;
        // 净化 dump 失败/skeleton 失败后不再处理后续窗口；staff 失败后后续窗口只补 skeleton
        // （保证收尾数据完整）；measure 失败后后续窗口补 skeleton+staff（baseline 在 measure
        // 之前已完成两者）。
        if (fatal_.has_value() && fatal_.stage != FatalStage::kStaff &&
            !is_measure_fatal(fatal_.stage)) {
            return;
        }
        if (!skeleton_.ensure_session(fatal_)) {
            return;
        }
        if (!process_skeleton_window(systems, systems_begin, allow_row_relayout)) {
            return;
        }
        const skeleton::ScoreMeta& meta = skeleton_.result().meta;
        const bool staff_stage =
            run.until == "staff" || run.until == "measure" || run.until == "write";
        const bool measure_stage = run.until == "measure" || run.until == "write";
        const std::size_t staff_begin = context_.staff_symbols.size();
        if (staff_stage && !process_staff_window(meta, staff_begin, allow_row_relayout)) {
            return;
        }
        const auto window_symbols =
            std::span<const measure::StaffSymbols>(context_.staff_symbols).subspan(staff_begin);
        if (measure_stage && !fatal_.has_value() &&
            !process_measure_window(meta, window_symbols, allow_row_relayout)) {
            return;
        }
    }

    // 窗口 skeleton 段：append/取裁片、crop dump、skeleton 终审；false 表示调用方应停止。
    bool process_skeleton_window(std::span<const purify::PurifiedSystem> systems,
                                 std::size_t systems_begin, bool allow_row_relayout) {
        const RunOptions& run = context_.run;
        // 1) skeleton：按系统条追加（虚拟页号取 system.system.page），取本窗口裁片。
        {
            const auto started = std::chrono::steady_clock::now();
            if (skeleton_.system_sort_printed()) {
                auto appended = skeleton_.append_window(systems);
                if (!appended) {
                    fail_window(appended.error(), FatalStage::kSkeleton);
                    return false;
                }
            } else {
                // 逐完整虚拟页 append：窗口边界/裁片集合不变；每页处理完即释放该页已消费的
                // 系统条帧（无 review 时立即生效），避免同窗下一页处理时整窗条带常驻。
                std::size_t local = 0;
                while (local < systems.size()) {
                    const int page = systems[local].system.page;
                    std::size_t next = local + 1;
                    while (next < systems.size() && systems[next].system.page == page) {
                        ++next;
                    }
                    if (auto appended =
                            skeleton_.append_window(systems.subspan(local, next - local));
                        !appended) {
                        fail_window(appended.error(), FatalStage::kSkeleton);
                        return false;
                    }
                    pages_.release_frames_through(review_, page_review_flushed_,
                                                  systems_begin + next);
                    local = next;
                }
            }
            auto taken = skeleton_.take_window();
            if (!taken) {
                fail_window(taken.error(), FatalStage::kSkeleton);
                return false;
            }
            skeleton_.window() = taken.take();
            skeleton_.add_ms(elapsed_ms(started));
        }

        // 2) 本窗口 skeleton 裁片 PNG（整曲 skeleton.json 收尾一次写）。
        if (run.dump && dump_crop_images(run)) {
            const auto started = std::chrono::steady_clock::now();
            if (auto dumped =
                    skeleton::dump_crops(skeleton_.window(), context_.dump_root / "skeleton");
                !dumped) {
                fail_window(dumped.error(), FatalStage::kSkeleton);
                return false;
            }
            pages_.add_dump_ms(elapsed_ms(started));
        }

        // 3) skeleton 阶段终审（--until skeleton；闭合页）。
        if (!fatal_.has_value() && run.review &&
            review_stage_is_final(run, ReviewStage::kSkeleton)) {
            flush_review(ReviewStage::kSkeleton, allow_row_relayout);
        }
        // skeleton 错误或 staff 失败（后续窗口只补 skeleton）：本窗口到此为止。
        if (fatal_.has_value() && !is_measure_fatal(fatal_.stage)) {
            return false;
        }
        return true;
    }

    // 窗口 staff 段；false 表示失败、调用方应停止。
    bool process_staff_window(const skeleton::ScoreMeta& meta, std::size_t staff_begin,
                              bool allow_row_relayout) {
        const RunOptions& run = context_.run;
        const bool multi_row = has_multiple_staff_rows(skeleton_.window().measures);
        const bool staff_review = run.review && review_stage_is_final(run, ReviewStage::kStaff);
        // staff 阶段终审（--until staff）：行数据跨窗累加，页闭合时 flush。
        if (!staff_.read_window(context_, meta, skeleton_.window(), staff_review && multi_row,
                                fatal_)) {
            return false;
        }
        const auto window_symbols =
            std::span<const measure::StaffSymbols>(context_.staff_symbols).subspan(staff_begin);
        if (staff_review) {
            flush_review(ReviewStage::kStaff, allow_row_relayout);
        }
        // --measure-index 单小节 staff review（窗口含该格时写一张；baseline 在 staff 阶段
        // 写，measure 失败时它也已落盘，故继续窗口同样补写）。
        if (review_png_full(run) && run.measure_index >= 0) {
            review_.write_single(skeleton_.window(), window_symbols);
        }
        return true;
    }

    // 窗口 measure 段；false 表示失败、调用方应停止。
    bool process_measure_window(const skeleton::ScoreMeta& meta,
                                std::span<const measure::StaffSymbols> window_symbols,
                                bool allow_row_relayout) {
        if (!measure_.read_window(context_, meta, skeleton_.window(), window_symbols, fatal_)) {
            return false;
        }
        const RunOptions& run = context_.run;
        if (run.review && review_stage_is_final(run, ReviewStage::kMeasure)) {
            flush_review(ReviewStage::kMeasure, allow_row_relayout);
        }
        return true;
    }

    PipelineContext& context_;
    WindowReviewCoordinator review_;
    PurifyPageStage pages_;
    SkeletonWindowStage skeleton_;
    // staff/measure 整曲累加状态（按窗口序、全局 index）；review 行数据跨窗累加
    // （页闭合 flush 用：--until staff 用 staff_.review_rows()；--until measure 非 write-all 用
    // measure_.review_rows()；write-all 用 context_.staff_rows）。
    StaffWindowStage staff_;
    MeasureWindowStage measure_;
    WindowFatal fatal_;
    int consumed_systems_{0};
    int next_review_page_{0};
    std::vector<int> page_system_end_;          // 页最后系统下标 +1
    std::vector<uint8_t> page_review_flushed_;  // 页 review 已处理
    bool single_window_batch_{false};
};

// V/S full review 的窗口策略：V 用增量行重排 writer；S 自然顺序逐页闭合；预检失败（V 零系统
// 页/系统条缺帧或 V 的系统不按页有序，或 S 页不可投影）整曲回退单窗口旧整批口径。
// P 与 minimal/no-review 正常逐窗（P 流式已在回调内）。
void configure_full_review_windows(PipelineContext& context, WindowPipeline& pipeline) {
    const RunOptions& run = context.run;
    if (run.until == "purify" || !review_png_full(run)) {
        return;
    }
    const purify::PurifyClass cls = context.purified.report.cls;
    if (cls != purify::PurifyClass::kV && cls != purify::PurifyClass::kS) {
        return;
    }
    bool pages_scorable = !context.purified.pages.empty();
    if (cls == purify::PurifyClass::kV) {
        // 零系统页不满足 RowRelayoutReviewWriter 契约：预检阶段回退单窗口批处理。
        pages_scorable = review_pages_support_row_relayout(context.purified);
    } else {
        for (std::size_t index = 0; index < context.purified.pages.size(); ++index) {
            if (!page_projectable(context.purified, index)) {
                pages_scorable = false;
                break;
            }
        }
    }
    bool page_ordered = true;
    int last_page = -1;
    for (const purify::PurifiedSystem& system : context.purified.systems) {
        if (system.system.page < last_page) {
            page_ordered = false;
            break;
        }
        last_page = system.system.page;
    }
    if (!pages_scorable || (cls == purify::PurifyClass::kV && !page_ordered)) {
        pipeline.enable_single_window_batch();
        return;
    }
    if (cls == purify::PurifyClass::kV) {
        pipeline.enable_row_relayout_writer(review_final_stage(run));
    }
}

} // namespace

// purify/skeleton/staff/measure/write 入口：P/auto→P 流式每页 consume 或 V/S/auto→V/S 批量、
// restack P 在 purify_finish 后 consume(true)；骨架/measure 按系统窗口消费。
int run_window_stages(PipelineContext& context) {
    WindowPipeline pipeline(context);
    const PurifyProgressCallback on_progress = [&pipeline](bool final_page) {
        // 窗口失败已缓冲：让净化循环跑完（purify.done 照常发出），finish 再统一报错。
        pipeline.consume(final_page);
    };
    if (auto exit_code = run_recognition_purify_stage(context, on_progress)) {
        return *exit_code;
    }
    configure_full_review_windows(context, pipeline);
    pipeline.consume(true);
    return pipeline.finish();
}

} // namespace aiaomr::cli
