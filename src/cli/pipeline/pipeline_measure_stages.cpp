#include "pipeline_stages.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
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

// staff 汇总：map 在 measure 循环前就要用，这里只合并“计数 + timings”两趟遍历。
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
// 仍走既有目标符号路径（不读 rows、行为/开销不变）。
bool has_multiple_staff_rows(const skeleton::SkeletonResult& skeleton) {
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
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

} // namespace

// staff：符头先全部检出，再检符干（--until staff 到此为止）；产物留给 measure 读休止用。
std::optional<int> run_staff_stage(PipelineContext& context) {
    const RunOptions& run = context.run;
    const skeleton::SkeletonResult& skeleton = context.skeleton.value();

    if (run.until == "staff" || run.until == "measure" || run.until == "write") {
        ScopedTimer staff_timer(context.timings, "staff");
        StaffStageResult staff_stage = read_staff_stage(skeleton);
        staff_timer.stop();
        if (staff_stage.error.has_value()) {
            return fail(*staff_stage.error, run.json);
        }
        context.staff_symbols = std::move(staff_stage.symbols);
        // S29：staff review 也要画非目标行；只在本阶段用，不写 context.staff_rows
        // （那是 measure/write 阶段的 T19B 语义）。
        std::vector<measure::StaffRowSymbols> staff_stage_rows = std::move(staff_stage.rows);
        const fs::path stage = fs::path(context.review_root) / run.review_group / context.song;
        if (run.review && review_stage_is_final(run, ReviewStage::kStaff)) {
            const std::size_t review_pages = review_minimal(run) ? 1 : 0;
            const std::vector<measure::StaffRowSymbols>* staff_rows =
                has_multiple_staff_rows(skeleton) ? &staff_stage_rows : nullptr;
            auto rendered =
                write_page_review(context.purified, &skeleton, nullptr, &context.staff_symbols,
                                  staff_rows, ReviewStage::kStaff, stage, review_pages);
            if (!rendered) {
                record_review_failure(context, "staff", "write", rendered.error().message);
            } else {
                context.review_stats.total_ms += rendered.value().total_ms;
                context.review_stats.pages += rendered.value().pages;
            }
            if (rendered) {
                if (auto indexed = update_review_index(context.review_index_root, run, context.song,
                                                       context.review_instrument(),
                                                       review_stages_through(ReviewStage::kStaff));
                    !indexed) {
                    record_review_failure(context, "staff", "index", indexed.error().message);
                }
            }
        }
        // S32：--measure-index 不再只在 staff 为 final stage 时生效；--until measure/write 下也
        // 写该小节的 staff review 图（此前静默忽略、退出码 0，help 也没写这个限制）。
        if (review_png_full(run) && run.measure_index >= 0) {
            for (const skeleton::MeasureCrop& crop : skeleton.measures) {
                if (crop.index != run.measure_index) {
                    continue;
                }
                for (const measure::StaffSymbols& symbols : context.staff_symbols) {
                    if (symbols.index == crop.index) {
                        auto single = write_single_measure_review(
                            crop, symbols,
                            stage /
                                ("measure_" + std::to_string(crop.index) + ".staff.review.png"));
                        if (!single) {
                            record_review_failure(context, "staff", "write",
                                                  "measure_" + std::to_string(crop.index) + ": " +
                                                      single.error().message);
                        } else {
                            context.review_stats.total_ms += single.value().total_ms;
                            context.review_stats.pages += single.value().pages;
                        }
                        break;
                    }
                }
            }
        }
        if (run.dump || run.review) {
            ScopedTimer dump_timer(context.timings, "dump");
            if (auto written =
                    dump_layer_both(context, "staff", false,
                                    [&](const DumpOptions& options, bool) -> common::Result<void> {
                                        return measure::dump_staff(context.staff_symbols, options);
                                    });
                !written) {
                return fail(written.error(), run.json);
            }
        }
        const StaffAggregate staff = aggregate_staff(context.staff_symbols);
        const auto tenth = [](double value) { return std::lround(value * 10.0) / 10.0; };
        emit_event(run.json, "staff.done",
                   Json{{"cells", context.staff_symbols.size()},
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
                        {"cells_ms", to_json(summarize(staff_stage.cell_ms))}});
    }
    if (run.until == "staff") {
        const int exit_code =
            finish_event(context, Json{{"song", context.song}, {"until", "staff"}});
        if (!run.json) {
            std::cout << "staff: cells=" << context.staff_symbols.size() << "\n";
        }
        return exit_code;
    }
    return std::nullopt;
}

// measure：逐显示格读 TAB（多小节休止格产空 columns，展开归 M4）；流水线终点。
int run_measure_stage(PipelineContext& context) {
    const RunOptions& run = context.run;
    const skeleton::SkeletonResult& skeleton = context.skeleton.value();

    auto measure_options_result = measure::load_options(context.config);
    if (!measure_options_result) {
        return fail(measure_options_result.error(), run.json);
    }
    measure::ReadOptions measure_options = measure_options_result.take();
    auto rest_options_result = measure::load_rest_options(context.config);
    if (!rest_options_result) {
        return fail(rest_options_result.error(), run.json);
    }
    measure::RestOptions rest_options = rest_options_result.take();
    emit_event(run.json, "measure.started", Json{{"cells", skeleton.measures.size()}});
    // A2：多小节休止/无 TAB/audit 调度/整格失败占位都在 measure::read_measure_cells；
    // 逐格并行（AIAOMR_THREADS=1 可退回串行做 A/B）与按 crop 顺序回填由层内保证。
    measure::MeasureCellsOptions cells_options;
    cells_options.read = measure_options;
    cells_options.rests = rest_options;
    // 残差墨迹覆盖审计（运行时自检）：只报告，不参与识别；供 dump/review/assessment 观测。
    cells_options.audit = measure::AuditOptions{};
    cells_options.run_audit = run.dump || run.review;
    ScopedTimer measure_timer(context.timings, "measure");
    auto cells_result = read_measure_stage_cells(skeleton, cells_options, context.staff_symbols);
    measure_timer.stop();
    if (!cells_result) {
        return fail(cells_result.error(), run.json);
    }
    measure::MeasureResult measure_result = cells_result.take();
    // 逐格耗时只统计真正读图的格子（旧口径）；总和用于判断 measure 是“格子多”还是“单格贵”。
    double rests_total_ms = 0.0;
    double audit_total_ms = 0.0;
    std::vector<double> cell_ms;
    cell_ms.reserve(measure_result.cells.size());
    for (const measure::MeasureCell& cell : measure_result.cells) {
        rests_total_ms += cell.rests_ms;
        audit_total_ms += cell.audit_ms;
        if (cell.read_attempted) {
            cell_ms.push_back(cell.read_ms);
        }
    }
    context.timings.add("measure_rests_sum", rests_total_ms);
    context.timings.add("measure_audit_sum", audit_total_ms);
    // A2 汇总单源：成功产出 TAB 数据的格数=0 即旧“没有任何格可读”（失败占位不算成功格）。
    const measure::MeasureSummary counts = measure::summarize(measure_result);
    if (counts.cells == 0) {
        // A2：全格失败时 run.failed 不能只有通用文案；把逐格失败项/原因拼进 message
        // （stderr 已逐条打印），保证失败原因在事件里也可观测。
        std::string message = "measure: no measure could be read";
        const common::Json failures = measure::cell_failures_json(measure_result);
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
        return fail(common::make_error(ErrorCode::kMeasureFailed, std::move(message)), run.json);
    }
    // T19B/T17：写全部轨时逐 kept staff 行读取（供 assemble）；多行系统 review 也需按行符号，
    // 因此都提到 measure review 之前。默认 target 写轨时 review 用行只放局部变量，不写入
    // context.staff_rows：保持 assemble/写出的 target 语义与默认路径开销不变。
    const bool write_all_rows =
        run.until == "write" && run.write_tracks.mode != WriteTracksMode::kTarget;
    const bool review_all_rows = run.review && has_multiple_staff_rows(skeleton);
    std::vector<measure::StaffRowSymbols> review_rows;
    if (write_all_rows || review_all_rows) {
        const std::vector<measure::MeasureCellInput> cell_inputs = measure_cell_inputs(skeleton);
        auto rows_stage = measure::read_measure_rows(skeleton, cell_inputs,
                                                     measure::StaffSymbolOptions{}, rest_options);
        if (!rows_stage) {
            return fail(rows_stage.error(), run.json);
        }
        measure::StaffRowsReadResult rows = rows_stage.take();
        report_cell_failures(rows.failures);
        if (write_all_rows) {
            context.staff_rows = std::move(rows.rows);
        } else {
            review_rows = std::move(rows.rows);
        }
    }
    const std::vector<measure::StaffRowSymbols>* review_staff_rows = nullptr;
    if (write_all_rows) {
        review_staff_rows = &context.staff_rows;
    } else if (review_all_rows) {
        review_staff_rows = &review_rows;
    }
    if (run.dump || run.review) {
        ScopedTimer dump_timer(context.timings, "dump");
        if (auto written = dump_layer_both(
                context, "measure", false,
                [&](const DumpOptions& options, bool is_review) -> common::Result<void> {
                    if (auto dumped = measure::dump(measure_result, options); !dumped) {
                        return dumped;
                    }
                    if (auto dumped =
                            measure::dump_rests(measure_result, options, "with_templates");
                        !dumped) {
                        return dumped;
                    }
                    // audit 只进 dump 目录；review 侧历来不写 audit.json。
                    if (!is_review) {
                        if (auto dumped = measure::dump_audits(measure_result, options); !dumped) {
                            return dumped;
                        }
                    }
                    return {};
                });
            !written) {
            return fail(written.error(), run.json);
        }
        if (run.review) {
            const fs::path stage = fs::path(context.review_root) / run.review_group / context.song;
            auto rendered = write_page_review(
                context.purified, &skeleton, &measure_result, &context.staff_symbols,
                review_staff_rows, ReviewStage::kMeasure, stage, review_minimal(run) ? 1 : 0);
            if (!rendered) {
                record_review_failure(context, "measure", "write", rendered.error().message);
            } else {
                context.review_stats.total_ms += rendered.value().total_ms;
                context.review_stats.pages += rendered.value().pages;
                if (auto indexed = update_review_index(
                        context.review_index_root, run, context.song, context.review_instrument(),
                        review_stages_through(ReviewStage::kMeasure));
                    !indexed) {
                    record_review_failure(context, "measure", "index", indexed.error().message);
                }
            }
        }
    }
    const bool audit_skipped = !(run.dump || run.review);
    Json summary = measure_summary(counts, audit_skipped);
    // A2：整格/子步骤失败项进入事件汇总（仅非空时出现，旧事件字段集保持兼容）。
    common::Json failures = measure::cell_failures_json(measure_result);
    if (!failures.empty()) {
        summary["cell_failures"] = std::move(failures);
    }
    emit_event(run.json, "measure.done", summary);
    if (run.until == "write") {
        // 产品 write 路径：assemble_layout -> native GP7 编码（beat 由节奏层后填，
        // 当前 beats 为空 → 写层按空小节记 lossy，不静默当完整）。
        return run_write_stage(context, measure_result);
    }
    Json finished = summary;
    finished["song"] = context.song;
    finished["until"] = "measure";
    finished["measure_cell_ms"] = to_json(summarize(cell_ms));
    const int exit_code = finish_event(context, std::move(finished));
    if (!run.json) {
        std::cout << "measure: cells=" << counts.cells << " columns=" << counts.columns
                  << " notes=" << counts.notes << " rests=" << counts.rests
                  << " abstained=" << counts.abstained << " failures=" << counts.failures << "\n";
    }
    return exit_code;
}

// --until write 收尾：装配 -> native GP7 编码，写出 <out>/<song>.gp 并暴露 lossy。
int run_write_stage(PipelineContext& context, const measure::MeasureResult& measures) {
    const RunOptions& run = context.run;
    const skeleton::SkeletonResult& skeleton = context.skeleton.value();
    const fs::path output_path = run.out / (context.song + ".gp");

    // skeleton 不读 BPM/调弦/作者（outline §1.4），metadata 由 CLI 显式提供；
    // 缺项由 assemble 记 warning，不在这里编造。
    assemble::WriterMetadata metadata;
    metadata.title = run.title.empty() ? context.song : run.title;
    metadata.artist = run.artist;
    metadata.tabber = run.tabber;
    metadata.tuning = run.tuning;
    metadata.tempo = run.tempo;
    metadata.fret_count = run.fret_count;
    metadata.clef_transpose = run.clef_transpose;
    emit_event(run.json, "write.started",
               Json{{"out", output_path.string()}, {"strict", run.strict}});

    auto staged = write_score(skeleton, measures, metadata, output_path, run.strict,
                              context.staff_symbols, context.staff_rows, run.write_tracks);
    if (!staged) {
        return fail(staged.error(), run.json);
    }
    const writers::WriteResult& written = staged.value().write;
    std::optional<writers::WriteResult> musicxml_written;
    if (run.musicxml) {
        writers::WriteOptions xml_options;
        xml_options.strict = run.strict;
        if (run.write_tracks.mode != WriteTracksMode::kTarget) {
            auto ids = resolve_write_tracks(run.write_tracks, staged.value().layout.document);
            if (!ids) {
                return fail(ids.error(), run.json);
            }
            xml_options.tracks = ids.take();
        }
        const fs::path xml_path = run.out / (context.song + ".musicxml");
        auto xml_written =
            writers::write_musicxml(staged.value().layout.document, xml_path, xml_options);
        if (!xml_written) {
            return fail(xml_written.error(), run.json);
        }
        musicxml_written = xml_written.take();
    }
    // 最终产物是 .gp：review 目录里也放一份，assessment/人工审核能直接打开成品。
    if (run.review) {
        const fs::path unit_dir = fs::path(context.review_root) / run.review_group / context.song;
        std::error_code ec;
        fs::create_directories(unit_dir, ec);
        const fs::path target = unit_dir / (context.song + ".gp");
        ec.clear();
        fs::copy_file(fs::path(written.output_path), target, fs::copy_options::overwrite_existing,
                      ec);
        if (ec) {
            record_review_failure(context, "write", "copy",
                                  "cannot copy final gp: " + ec.message());
        } else {
            std::vector<std::string> stages = review_stages_through(ReviewStage::kMeasure);
            stages.emplace_back("write");
            if (auto indexed = update_review_index(context.review_index_root, run, context.song,
                                                   context.review_instrument(), stages);
                !indexed) {
                record_review_failure(context, "write", "index", indexed.error().message);
            }
        }
    }
    if (run.dump) {
        const DumpOptions writers_dump{context.dump_root / "writers", false, true};
        if (auto dumped = assemble::dump(staged.value().layout.document, writers_dump); !dumped) {
            return fail(dumped.error(), run.json);
        }
        if (auto dumped = assemble::dump_alignment(staged.value().layout, writers_dump); !dumped) {
            return fail(dumped.error(), run.json);
        }
    }

    // write.done 与 run.finished 共用同一份写出摘要（同源字段：out/bytes/measures/
    // incomplete_beats/lossy/lossy_reasons；warnings 非空时才有；lossy_reasons 始终数组）。
    const Json data = write_result_json(written);
    emit_event(run.json, "write.done", data);
    for (const std::string& warning : written.warnings) {
        std::cerr << "aiaomr: warning: " << warning << "\n";
    }
    for (const assemble::LossyReason& reason : written.lossy_reasons) {
        std::cerr << "aiaomr: lossy: " << reason.code << ": " << reason.message << "\n";
    }
    if (!run.json) {
        std::cout << "write: out=" << written.output_path << " measures=" << written.measures
                  << " bytes=" << written.bytes << " incomplete_beats=" << written.incomplete_beats
                  << " lossy=" << (written.lossy ? "true" : "false") << "\n";
        if (musicxml_written.has_value()) {
            std::cout << "write: musicxml=" << musicxml_written->output_path
                      << " bytes=" << musicxml_written->bytes << "\n";
        }
    }
    // run.finished(until=write) = write.done 的同源摘要 + 通用收尾字段
    // （song/until/timings_ms/review_errors/review_render_*）。
    Json finished = data;
    finished["song"] = context.song;
    finished["until"] = "write";
    return finish_event(context, std::move(finished));
}

} // namespace aiaomr::cli
