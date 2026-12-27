#include "pipeline_stages.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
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
#include "measure_cells.hpp"
#include "../review/review_index.hpp"
#include "../review/review_page.hpp"
#include "staff_stage.hpp"
#include "write_stage.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::DumpOptions;
using common::ErrorCode;
using common::Json;

namespace {

// staff 汇总：staff.done 的计数与 timings 聚合；窗口累加后整曲一次发出。
struct StaffAggregate {
    int noteheads{0};
    int stems{0};
    int beams{0};
    int flags{0};
    measure::StaffSymbolTimings timings;
    measure::StaffSymbolCounts counts;
};

StaffAggregate aggregate_staff(const std::vector<measure::StaffSymbols>& symbols) {
    StaffAggregate aggregate;
    for (const measure::StaffSymbols& item : symbols) {
        aggregate.noteheads += static_cast<int>(item.noteheads.size());
        aggregate.stems += static_cast<int>(item.stems.size());
        aggregate.beams += static_cast<int>(item.beams.size());
        aggregate.flags += static_cast<int>(item.flags.size());
        aggregate.timings += item.timings;
        aggregate.counts.thresholded += item.counts.thresholded;
        aggregate.counts.local_max += item.counts.local_max;
        aggregate.counts.verified += item.counts.verified;
        aggregate.counts.hollow_checked += item.counts.hollow_checked;
    }
    return aggregate;
}

// measure.done 与 run.finished 共用同一份摘要，避免手工同步漏字段。
Json measure_summary(const measure::MeasureSummary& counts, bool audit_skipped) {
    return Json{{"cells", counts.cells},          {"columns", counts.columns},
                {"notes", counts.notes},          {"rests", counts.rests},
                {"abstained", counts.abstained},  {"failures", counts.failures},
                {"audit_skipped", audit_skipped}, {"audit_warnings", counts.audit_warnings}};
}

// 多 staff 行系统（如钢琴双谱表）：review 需按行取 T17 StaffRowSymbols 才能画全部行；单行/legacy
// 仍走既有目标符号路径。窗口按页切，单行/多行混排单元见交付报告（34 单元均整曲同构）。
bool has_multiple_staff_rows(std::span<const skeleton::MeasureCrop> measures) {
    for (const skeleton::MeasureCrop& crop : measures) {
        int count = 0;
        for (const skeleton::MeasureRow& row : crop.rows) {
            if (row.kind == skeleton::RowKind::kStaff && row.lines.size() >= 2) {
                ++count;
            }
        }
        if (count > 1) {
            return true;
        }
    }
    return false;
}

// 窗口结束时释放页像素（仅 P 非 full 页图 dump）：report/systems 走 image_width/height 快照，
// 页图/掩码/系统行裁片像素不再被后续窗口或 review 使用。
void release_page_pixels(purify::PurifiedPage& page) {
    page.image = common::Image{};
    page.mask = purify::Mask{};
    for (purify::ScoreSystem& system : page.systems) {
        for (purify::RowLine& row : system.rows) {
            if (row.crop.has_value()) {
                row.crop->image = common::Image{};
            }
        }
    }
}

// 窗口内失败阶段：决定收尾时补发哪些 baseline 已完成的事件/产物（skeleton < staff < measure）。
enum class FatalStage { kNone, kSkeleton, kStaff, kMeasureOptions, kMeasure };

int fatal_rank(FatalStage stage) {
    switch (stage) {
    case FatalStage::kSkeleton:
        return 0;
    case FatalStage::kStaff:
        return 1;
    case FatalStage::kMeasureOptions:
    case FatalStage::kMeasure:
        return 2;
    case FatalStage::kNone:
        break;
    }
    return 3;
}

bool is_measure_fatal(FatalStage stage) {
    return stage == FatalStage::kMeasureOptions || stage == FatalStage::kMeasure;
}

// 窗口化的 skeleton/staff/measure/review/write 流水线：一个窗口 = 连续 K 页（尾窗可短）。
// P 在识别净化循环内逐窗 process_window（页图/裁片窗口结束即释放）；V/S/auto 净化后用
// process_single_window 把全部页作为一个窗口（保留页图与旧 V 行重排口径）。
// 事件/失败统一在 finish() 按批处理顺序补发；窗口处理期间保持静默（review 写失败也只缓冲）。
class WindowPipeline {
  public:
    explicit WindowPipeline(PipelineContext& context) : context_(context) {}

    void process_window(std::span<const purify::PurifiedPage> pages, int offset,
                        bool allow_row_relayout) {
        if (pages.empty()) {
            return;
        }
        const RunOptions& run = context_.run;
        const std::string& until = run.until;
        // skeleton 失败后不再处理后续窗口；staff 失败后后续窗口只补 skeleton（保证收尾数据完整）；
        // measure 失败后后续窗口补 skeleton+staff（baseline 在 measure 之前已完成两者）。
        if (fatal_.has_value() && fatal_stage_ != FatalStage::kStaff &&
            !is_measure_fatal(fatal_stage_)) {
            return;
        }
        if (!ensure_session()) {
            return;
        }
        // 1) skeleton：append 本窗口页、take 本窗口裁片（像素移出 session）。
        {
            const auto started = std::chrono::steady_clock::now();
            auto appended = session_->append_window(pages, offset);
            if (!appended) {
                fail_window(appended.error(), FatalStage::kSkeleton);
                return;
            }
            auto taken = session_->take_window();
            if (!taken) {
                fail_window(taken.error(), FatalStage::kSkeleton);
                return;
            }
            window_ = taken.take();
            skeleton_ms_ += elapsed_ms(started);
        }
        page_offset_ = offset;
        page_count_ = pages.size();
        pages_processed_ = static_cast<std::size_t>(offset) + pages.size();
        const skeleton::ScoreMeta& meta = session_->result().meta;

        // 2) 本窗口 skeleton 裁片 PNG（整曲 skeleton.json 收尾一次写）。
        if (run.dump && dump_crop_images(run)) {
            const auto started = std::chrono::steady_clock::now();
            if (auto dumped = skeleton::dump_crops(window_, context_.dump_root / "skeleton");
                !dumped) {
                fail_window(dumped.error(), FatalStage::kSkeleton);
                release_window(pages, offset);
                return;
            }
            window_dump_ms_ += elapsed_ms(started);
        }

        // 3) skeleton 阶段终审（--until skeleton；页面切片即本窗口）。
        if (!fatal_.has_value() && run.review &&
            review_stage_is_final(run, ReviewStage::kSkeleton)) {
            render_review(ReviewStage::kSkeleton, {}, {}, {}, allow_row_relayout);
        }
        // skeleton 错误或 staff 失败（后续窗口只补 skeleton）：本窗口到此为止。
        if (fatal_.has_value() && !is_measure_fatal(fatal_stage_)) {
            release_window(pages, offset);
            return;
        }

        const bool staff_stage = until == "staff" || until == "measure" || until == "write";
        const bool measure_stage = until == "measure" || until == "write";

        // 4) staff：逐格读符头/符干 + 逐 kept 行（窗口帧）。
        const std::size_t staff_begin = context_.staff_symbols.size();
        if (staff_stage) {
            const auto started = std::chrono::steady_clock::now();
            StaffStageResult stage = read_staff_stage(meta, window_);
            staff_ms_ += elapsed_ms(started);
            if (stage.error.has_value()) {
                fail_window(*stage.error, FatalStage::kStaff);
                release_window(pages, offset);
                return;
            }
            context_.staff_symbols.insert(context_.staff_symbols.end(),
                                          std::make_move_iterator(stage.symbols.begin()),
                                          std::make_move_iterator(stage.symbols.end()));
            staff_cell_ms_.insert(staff_cell_ms_.end(), stage.cell_ms.begin(), stage.cell_ms.end());
            std::vector<measure::StaffRowSymbols> staff_window_rows = std::move(stage.rows);
            const auto window_symbols =
                std::span<const measure::StaffSymbols>(context_.staff_symbols).subspan(staff_begin);
            const bool multi_row = has_multiple_staff_rows(window_.measures);
            // 4a) staff 阶段终审（--until staff）。
            if (!fatal_.has_value() && run.review &&
                review_stage_is_final(run, ReviewStage::kStaff)) {
                const auto rows = multi_row
                                      ? std::span<const measure::StaffRowSymbols>(staff_window_rows)
                                      : std::span<const measure::StaffRowSymbols>{};
                render_review(ReviewStage::kStaff, window_symbols, rows, {}, allow_row_relayout);
            }
            // 4b) --measure-index 单小节 staff review（窗口含该格时写一张；baseline 在 staff 阶段
            // 写，measure 失败时它也已落盘，故继续窗口同样补写）。
            if (review_png_full(run) && run.measure_index >= 0) {
                write_single_review(window_symbols);
            }
        }
        const auto window_symbols =
            std::span<const measure::StaffSymbols>(context_.staff_symbols).subspan(staff_begin);

        // 5) measure：TAB/休止/审计 +（write 全轨或 review 多行时）逐 kept 行读取。
        if (measure_stage && !fatal_.has_value()) {
            if (!ensure_measure_options()) {
                release_window(pages, offset);
                return;
            }
            const std::size_t measure_begin = measure_result_.cells.size();
            const auto started = std::chrono::steady_clock::now();
            auto cells_result =
                read_measure_stage_cells(meta, window_, *cells_options_, window_symbols);
            measure_ms_ += elapsed_ms(started);
            if (!cells_result) {
                fail_window(cells_result.error(), FatalStage::kMeasure);
                release_window(pages, offset);
                return;
            }
            measure::MeasureResult window_cells = cells_result.take();
            measure_result_.cells.insert(measure_result_.cells.end(),
                                         std::make_move_iterator(window_cells.cells.begin()),
                                         std::make_move_iterator(window_cells.cells.end()));
            // 逐 kept 行：--until write 全轨写出或 review 多行系统需要；旧口径只在这里读。
            const bool write_all_rows =
                until == "write" && run.write_tracks.mode != WriteTracksMode::kTarget;
            const bool review_all_rows = run.review && has_multiple_staff_rows(window_.measures);
            const std::size_t rows_begin = context_.staff_rows.size();
            std::vector<measure::StaffRowSymbols> review_rows;
            bool has_rows = false;
            if (write_all_rows || review_all_rows) {
                const std::vector<measure::MeasureCellInput> inputs =
                    measure_cell_inputs(window_.measures);
                auto rows_stage = measure::read_measure_rows(
                    meta, window_, inputs, measure::StaffSymbolOptions{}, rest_options_.value());
                if (!rows_stage) {
                    fail_window(rows_stage.error(), FatalStage::kMeasure);
                    release_window(pages, offset);
                    return;
                }
                measure::StaffRowsReadResult rows = rows_stage.take();
                report_cell_failures(rows.failures);
                has_rows = true;
                if (write_all_rows) {
                    context_.staff_rows.insert(context_.staff_rows.end(),
                                               std::make_move_iterator(rows.rows.begin()),
                                               std::make_move_iterator(rows.rows.end()));
                } else {
                    review_rows = std::move(rows.rows);
                }
            }
            if (run.review && review_stage_is_final(run, ReviewStage::kMeasure)) {
                std::span<const measure::StaffRowSymbols> rows_span;
                if (has_rows) {
                    rows_span = write_all_rows
                                    ? std::span<const measure::StaffRowSymbols>(context_.staff_rows)
                                          .subspan(rows_begin)
                                    : std::span<const measure::StaffRowSymbols>(review_rows);
                }
                const auto cells_span = std::span<const measure::MeasureCell>(measure_result_.cells)
                                            .subspan(measure_begin);
                render_review(ReviewStage::kMeasure, window_symbols, rows_span, cells_span,
                              allow_row_relayout);
            }
        }

        // 6) 释放本窗口：裁片像素（window_）与 P 页图/掩码（full 页图 dump 时保留页图）。
        release_window(pages, offset);
    }

    // P restack 等非流式净化：对 context.purified.pages 从已处理位置起按窗口大小补跑。
    void process_remaining_windows() {
        const std::size_t total = context_.purified.pages.size();
        const std::size_t window_pages =
            static_cast<std::size_t>(std::max(1, context_.run.window_pages));
        while (pages_processed_ < total) {
            if (fatal_.has_value() && fatal_stage_ != FatalStage::kStaff &&
                !is_measure_fatal(fatal_stage_)) {
                return;
            }
            const std::size_t start = pages_processed_;
            const std::size_t end = std::min(start + window_pages, total);
            const std::span<const purify::PurifiedPage> pages(
                context_.purified.pages.data() + start, end - start);
            process_window(pages, static_cast<int>(start), false);
        }
    }

    // V/S/auto：全部页作为一个窗口（allow_row_relayout=true 保留旧 V 内容页/行重排口径）。
    void process_single_window() {
        process_window(std::span<const purify::PurifiedPage>(context_.purified.pages), 0, true);
    }

    // 收尾：session.finish -> 整曲 dump -> 延迟事件（skeleton.started/done、staff.done、
    // measure.started/done、write.*）-> run.finished。总是返回退出码。
    int finish() {
        const RunOptions& run = context_.run;
        const std::string& until = run.until;
        emit_event(run.json, "skeleton.started", Json{{"pages", context_.purified.pages.size()}});
        if (fatal_.has_value() && fatal_stage_ == FatalStage::kSkeleton) {
            return fail(*fatal_, run.json);
        }
        if (!session_) {
            return fail(common::make_error(ErrorCode::kSkeletonFailed,
                                           "skeleton: purified set has no pages"),
                        run.json);
        }
        {
            const auto started = std::chrono::steady_clock::now();
            auto finished = session_->finish();
            skeleton_ms_ += elapsed_ms(started);
            if (!finished) {
                return fail(finished.error(), run.json);
            }
            context_.skeleton = session_->take_result();
        }
        if (run.dump || run.review) {
            context_.timings.add("dump", window_dump_ms_);
        }
        context_.timings.add("skeleton", skeleton_ms_);
        const skeleton::SkeletonResult& skeleton = context_.skeleton.value();
        // 整曲 skeleton JSON（裁片 PNG 已在窗口内写；review 也已按窗口写）。staff/measure 失败时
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
        flush_review_failures("skeleton");
        if (run.review && review_stage_is_final(run, ReviewStage::kSkeleton)) {
            if (auto indexed = update_review_index(context_.review_index_root, run, context_.song,
                                                   context_.review_instrument(),
                                                   review_stages_through(ReviewStage::kSkeleton));
                !indexed) {
                record_review_failure(context_, "skeleton", "index", indexed.error().message);
            }
        }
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
        if (fatal_.has_value() && fatal_stage_ == FatalStage::kStaff) {
            // baseline：skeleton 阶段完成后在 staff 阶段失败（无 staff.done）。
            flush_review_failures("staff");
            flush_review_failures("measure");
            return fail(*fatal_, run.json);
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

        // staff：整曲汇总 + staff.json + review index + staff.done。
        context_.timings.add("staff", staff_ms_);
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
        flush_review_failures("staff");
        if (run.review && review_stage_is_final(run, ReviewStage::kStaff)) {
            if (auto indexed = update_review_index(context_.review_index_root, run, context_.song,
                                                   context_.review_instrument(),
                                                   review_stages_through(ReviewStage::kStaff));
                !indexed) {
                record_review_failure(context_, "staff", "index", indexed.error().message);
            }
        }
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
                     {"cells_ms", to_json(summarize(staff_cell_ms_))}});
        }
        if (fatal_.has_value()) {
            // measure 选项/读取失败：baseline 在 staff.done 之后失败；选项加载失败不发
            // measure.started（baseline 先 load_options 再 emit），读取失败已发 measure.started。
            flush_review_failures("measure");
            if (fatal_stage_ == FatalStage::kMeasure) {
                emit_event(run.json, "measure.started", Json{{"cells", skeleton.measures.size()}});
            }
            return fail(*fatal_, run.json);
        }
        if (until == "staff") {
            const int exit_code =
                finish_event(context_, Json{{"song", context_.song}, {"until", "staff"}});
            if (!run.json) {
                std::cout << "staff: cells=" << context_.staff_symbols.size() << "\n";
            }
            return exit_code;
        }

        // measure：整曲摘要 + dump + review index + measure.done；--until write 继续写谱。
        context_.timings.add("measure", measure_ms_);
        double rests_total_ms = 0.0;
        double audit_total_ms = 0.0;
        std::vector<double> cell_ms;
        cell_ms.reserve(measure_result_.cells.size());
        for (const measure::MeasureCell& cell : measure_result_.cells) {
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
        const measure::MeasureSummary counts = measure::summarize(measure_result_);
        if (counts.cells == 0) {
            std::string message = "measure: no measure could be read";
            const common::Json failures = measure::cell_failures_json(measure_result_);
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
                        if (auto dumped = measure::dump(measure_result_, options); !dumped) {
                            return dumped;
                        }
                        if (auto dumped =
                                measure::dump_rests(measure_result_, options, "with_templates");
                            !dumped) {
                            return dumped;
                        }
                        // audit 只进 dump 目录；review 侧历来不写 audit.json。
                        if (!is_review) {
                            if (auto dumped = measure::dump_audits(measure_result_, options);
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
        flush_review_failures("measure");
        if (run.review && review_stage_is_final(run, ReviewStage::kMeasure)) {
            if (auto indexed = update_review_index(context_.review_index_root, run, context_.song,
                                                   context_.review_instrument(),
                                                   review_stages_through(ReviewStage::kMeasure));
                !indexed) {
                record_review_failure(context_, "measure", "index", indexed.error().message);
            }
        }
        const bool audit_skipped = !(run.dump || run.review);
        Json summary = measure_summary(counts, audit_skipped);
        common::Json failures = measure::cell_failures_json(measure_result_);
        if (!failures.empty()) {
            summary["cell_failures"] = std::move(failures);
        }
        emit_event(run.json, "measure.done", summary);
        if (until == "write") {
            return run_write_stage(context_, measure_result_);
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
    bool ensure_session() {
        if (session_) {
            return true;
        }
        auto loaded = skeleton::load_options(context_.config);
        if (!loaded) {
            fail_window(loaded.error(), FatalStage::kSkeleton);
            return false;
        }
        skeleton::SkeletonOptions options = loaded.take();
        const RunOptions& run = context_.run;
        // staff/tab 子图只在 core/crops/full dump 或 review 需要；eval 仅写 measure crop；
        // 默认运行让 measure 按 box 现裁。
        options.keep_crop_sub_images = dump_staff_tab_images(run) || review_png_full(run);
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
        options.window_pages = run.window_pages;
        // 输入域来自净化结果（P 流式首窗时已由 purify_append 写入 cls；V/S/auto 整批已完）。
        options.input_class = context_.purified.report.cls;
        session_ = std::make_unique<skeleton::SkeletonSession>(options);
        return true;
    }

    bool ensure_measure_options() {
        if (cells_options_.has_value()) {
            return true;
        }
        auto measure_options_result = measure::load_options(context_.config);
        if (!measure_options_result) {
            fail_window(measure_options_result.error(), FatalStage::kMeasureOptions);
            return false;
        }
        auto rest_options_result = measure::load_rest_options(context_.config);
        if (!rest_options_result) {
            fail_window(rest_options_result.error(), FatalStage::kMeasureOptions);
            return false;
        }
        rest_options_ = rest_options_result.take();
        measure::MeasureCellsOptions cells_options;
        cells_options.read = measure_options_result.take();
        cells_options.rests = rest_options_.value();
        // 残差墨迹覆盖审计（运行时自检）：只报告，不参与识别；供 dump/review/assessment 观测。
        cells_options.audit = measure::AuditOptions{};
        cells_options.run_audit = context_.run.dump || context_.run.review;
        cells_options_ = std::move(cells_options);
        return true;
    }

    // 首个（阶段顺序最早的）错误为准：baseline 顺序 skeleton -> staff -> measure。
    void fail_window(const common::Error& error, FatalStage stage) {
        if (!fatal_.has_value() || fatal_rank(stage) < fatal_rank(fatal_stage_)) {
            fatal_ = error;
            fatal_stage_ = stage;
        }
    }

    // 窗口结束释放：裁片像素总是释放；P 页图/掩码在非 full 页图 dump 时释放。
    void release_window(std::span<const purify::PurifiedPage> pages, int offset) {
        window_ = skeleton::MeasureCropWindow{};
        if (context_.run.class_arg == "P" && !dump_page_images(context_.run)) {
            for (std::size_t index = 0; index < pages.size(); ++index) {
                release_page_pixels(
                    context_.purified.pages[static_cast<std::size_t>(offset) + index]);
            }
        }
    }

    // review 写失败先缓冲，finish() 在 baseline 对应阶段位置发出 review.write_failed。
    void buffer_review_failure(const std::string& stage, const std::string& operation,
                               const std::string& message) {
        pending_review_failures_.push_back(ReviewFailure{stage, operation, message});
    }

    void flush_review_failures(std::string_view stage) {
        for (const ReviewFailure& failure : pending_review_failures_) {
            if (failure.stage == stage) {
                record_review_failure(context_, failure.stage, failure.operation, failure.message);
            }
        }
        pending_review_failures_.erase(std::remove_if(pending_review_failures_.begin(),
                                                      pending_review_failures_.end(),
                                                      [stage](const ReviewFailure& failure) {
                                                          return failure.stage == stage;
                                                      }),
                                       pending_review_failures_.end());
    }

    // 窗口 review（仅终审阶段）：full 每窗追加 annotations（首窗覆盖），minimal 只写首窗 1 页。
    // 首窗失败后停止后续窗口（不把后续 items 追加进缺失/不完整的 annotations；失败已记录）。
    void render_review(ReviewStage stage, std::span<const measure::StaffSymbols> symbols,
                       std::span<const measure::StaffRowSymbols> staff_rows,
                       std::span<const measure::MeasureCell> cells, bool allow_row_relayout) {
        const RunOptions& run = context_.run;
        if (review_failed_ || (review_minimal(run) && review_started_)) {
            return;
        }
        ReviewWindow view;
        view.pages = std::span<const purify::PurifiedPage>(context_.purified.pages)
                         .subspan(static_cast<std::size_t>(page_offset_), page_count_);
        view.report = &context_.purified.report;
        view.meta = &session_->result().meta;
        view.measures = window_.measures;
        view.cells = cells;
        view.symbols = symbols;
        view.staff_rows = staff_rows;
        view.allow_row_relayout = allow_row_relayout;
        const fs::path dir = fs::path(context_.review_root) / run.review_group / context_.song;
        auto rendered =
            write_review_window(view, stage, dir, review_minimal(run) ? 1 : 0, review_started_);
        review_started_ = true;
        if (!rendered) {
            review_failed_ = true;
            buffer_review_failure(review_stage_name(stage), "write", rendered.error().message);
            return;
        }
        context_.review_stats.total_ms += rendered.value().total_ms;
        context_.review_stats.pages += rendered.value().pages;
    }

    // --measure-index：窗口含该格时写单小节 staff review 图（新 API 传窗口裁片像素）。
    void write_single_review(std::span<const measure::StaffSymbols> window_symbols) {
        const RunOptions& run = context_.run;
        const fs::path stage = fs::path(context_.review_root) / run.review_group / context_.song;
        for (std::size_t position = 0; position < window_.measures.size(); ++position) {
            const skeleton::MeasureCrop& crop = window_.measures[position];
            if (crop.index != run.measure_index) {
                continue;
            }
            for (const measure::StaffSymbols& symbols : window_symbols) {
                if (symbols.index != crop.index) {
                    continue;
                }
                auto single = write_single_measure_review(
                    crop, window_.images[position], symbols,
                    stage / ("measure_" + std::to_string(crop.index) + ".staff.review.png"));
                if (!single) {
                    buffer_review_failure("staff", "write",
                                          "measure_" + std::to_string(crop.index) + ": " +
                                              single.error().message);
                } else {
                    context_.review_stats.total_ms += single.value().total_ms;
                    context_.review_stats.pages += single.value().pages;
                }
                break;
            }
        }
    }

    PipelineContext& context_;
    std::unique_ptr<skeleton::SkeletonSession> session_;
    skeleton::MeasureCropWindow window_; // 当前窗口裁片（窗口结束释放）
    std::optional<measure::MeasureCellsOptions> cells_options_;
    std::optional<measure::RestOptions> rest_options_;
    measure::MeasureResult measure_result_; // 整曲累加（按窗口序，全局 index）
    std::vector<double> staff_cell_ms_;     // 整曲累加（staff.done.cells_ms）
    std::vector<ReviewFailure> pending_review_failures_;
    std::optional<common::Error> fatal_;
    FatalStage fatal_stage_{FatalStage::kNone};
    int page_offset_{0};
    std::size_t page_count_{0};
    std::size_t pages_processed_{0};
    bool review_started_{false};
    bool review_failed_{false};
    double skeleton_ms_{0.0};
    double staff_ms_{0.0};
    double measure_ms_{0.0};
    double window_dump_ms_{0.0}; // 仅裁片 PNG 写盘；review 渲染只进 review_stats
};

} // namespace

// skeleton/staff/measure/write 入口：P 融合（识别净化循环内逐窗）或 V/S/auto 单窗。
int run_window_stages(PipelineContext& context) {
    WindowPipeline pipeline(context);
    if (context.run.class_arg == "P") {
        const WindowCallback on_window = [&pipeline](std::span<const purify::PurifiedPage> pages,
                                                     int page_offset) -> std::optional<int> {
            pipeline.process_window(pages, page_offset, false);
            // 窗口失败已记录：让净化循环跑完（purify.done 照常发出），finish 再统一报错。
            return std::nullopt;
        };
        if (auto exit_code = run_recognition_purify_stage(context, on_window)) {
            return *exit_code;
        }
        // restack 等非流式 P：净化整批完成后按窗口补跑（流式路径已全部处理）。
        pipeline.process_remaining_windows();
    } else {
        // V/S/auto：单窗整批（allow_row_relayout=true 保留旧 V 内容页/行序重排口径）。
        if (auto exit_code = run_recognition_purify_stage(context)) {
            return *exit_code;
        }
        pipeline.process_single_window();
    }
    return pipeline.finish();
}

} // namespace aiaomr::cli
