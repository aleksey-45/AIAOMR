#include "pipeline_stages.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "cell_failure.hpp"
#include "../core/events.hpp"
#include "measure_cells.hpp"
#include "parallel_cells.hpp"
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

// measure 层逐格结果的汇总计数；口径与 measure.json 的 summary 一致（事件/退出码用）。
struct MeasureCounts {
    int cells{0};
    int columns{0};
    int notes{0};
    int abstained{0};
    int rests{0};
};

MeasureCounts count_measures(const measure::MeasureResult& result) {
    MeasureCounts counts;
    // cells 是唯一真源：逐格汇总 TAB 与休止，不再按三个并行 vector 分别口径。
    for (const measure::MeasureCell& cell : result.cells) {
        if (cell.measure.has_value()) {
            const measure::MeasureData& data = *cell.measure;
            ++counts.cells;
            counts.columns += static_cast<int>(data.columns.size());
            for (const measure::TabColumn& column : data.columns) {
                counts.notes += static_cast<int>(column.notes.size());
            }
            if (data.abstain.has_value()) {
                ++counts.abstained;
            }
        }
        if (cell.rests.has_value()) {
            counts.rests += static_cast<int>(cell.rests->rests.size());
        }
    }
    return counts;
}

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

const measure::StaffSymbols* find_symbols(const PipelineContext& context, int index) {
    const auto found = context.staff_by_index.find(index);
    return found == context.staff_by_index.end() ? nullptr : found->second;
}

// measure.done 与 run.finished 共用同一份摘要，避免手工同步漏字段。
Json measure_summary(const MeasureCounts& counts, int failures, int audit_candidates,
                     int audit_cells_with_candidates, int audit_warnings, bool audit_skipped) {
    return Json{{"cells", counts.cells},
                {"columns", counts.columns},
                {"notes", counts.notes},
                {"rests", counts.rests},
                {"abstained", counts.abstained},
                {"failures", failures},
                {"audit_skipped", audit_skipped},
                {"audit_cells_with_candidates", audit_cells_with_candidates},
                {"audit_candidates", audit_candidates},
                {"audit_warnings", audit_warnings}};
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
        context.staff_symbols = std::move(staff_stage.symbols);
        for (const measure::StaffSymbols& symbols : context.staff_symbols) {
            context.staff_by_index[symbols.index] = &symbols;
        }
        if (run.review && review_stage_is_final(run, ReviewStage::kStaff)) {
            const fs::path stage = fs::path(context.review_root) / run.review_group / context.song;
            const std::size_t review_pages = review_minimal(run) ? 1 : 0;
            auto rendered =
                write_page_review(context.purified, &skeleton, nullptr, &context.staff_symbols,
                                  ReviewStage::kStaff, stage, review_pages);
            if (!rendered) {
                record_review_failure(context, "staff", "write", rendered.error().message);
            } else {
                context.review_stats.total_ms += rendered.value().total_ms;
                context.review_stats.pages += rendered.value().pages;
            }
            if (review_png_full(run) && run.measure_index >= 0) {
                for (const skeleton::MeasureCrop& crop : skeleton.measures) {
                    if (crop.index != run.measure_index) {
                        continue;
                    }
                    for (const measure::StaffSymbols& symbols : context.staff_symbols) {
                        if (symbols.index == crop.index) {
                            auto single = write_single_measure_review(
                                crop, symbols,
                                stage / ("measure_" + std::to_string(crop.index) +
                                         ".staff.review.png"));
                            if (!single) {
                                record_review_failure(context, "staff", "write",
                                                      "measure_" + std::to_string(crop.index) +
                                                          ": " + single.error().message);
                            } else {
                                context.review_stats.total_ms += single.value().total_ms;
                                context.review_stats.pages += single.value().pages;
                            }
                            break;
                        }
                    }
                }
            }
            if (rendered) {
                if (auto indexed = update_review_index(context.review_index_root, run, context.song,
                                                       review_stages_through(ReviewStage::kStaff));
                    !indexed) {
                    record_review_failure(context, "staff", "index", indexed.error().message);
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
    measure::MeasureResult measure_result;
    measure_result.cells.reserve(skeleton.measures.size());
    // 残差墨迹覆盖审计（运行时自检）：只报告，不参与识别；供 dump/review/assessment 观测。
    const measure::AuditOptions audit_options;
    std::vector<int> failed_cells;
    failed_cells.reserve(skeleton.measures.size());
    // 逐格耗时用于判断 measure 是“格子多”还是“单格贵”；只统计真正读图的格子。
    std::vector<double> cell_ms;
    cell_ms.reserve(skeleton.measures.size());
    // 逐格读图（read_measure → read_rests → audit）在格子之间没有共享可变状态，按格并行
    // （parallel_cells.hpp；AIAOMR_THREADS=1 可退回串行做 A/B）；结果按 crop 顺序回填，
    // 保证 measure.json/事件与串行路径逐字节一致。
    const std::size_t cell_count = skeleton.measures.size();
    std::vector<MeasureCellOutcome> outcomes(cell_count);
    ScopedTimer measure_timer(context.timings, "measure");
    parallel_for_cells(cell_count, [&](std::size_t index) {
        const skeleton::MeasureCrop& crop = skeleton.measures[index];
        outcomes[index] = read_measure_cell(crop, skeleton.meta.string_count, measure_options,
                                            rest_options, audit_options, run.dump || run.review,
                                            find_symbols(context, crop.index));
    });
    measure_timer.stop();
    // 按格序串行回填：失败诊断（stderr）、cell_ms 与 measure.json 的 cell 顺序都与旧路径一致。
    double rests_total_ms = 0.0;
    double audit_total_ms = 0.0;
    for (std::size_t index = 0; index < cell_count; ++index) {
        MeasureCellOutcome& outcome = outcomes[index];
        const int cell_index = skeleton.measures[index].index;
        rests_total_ms += outcome.rests_ms;
        audit_total_ms += outcome.audit_ms;
        if (outcome.read_attempted) {
            cell_ms.push_back(outcome.read_ms);
        }
        if (outcome.measure_error.has_value()) {
            failed_cells.push_back(cell_index);
            // measure 读失败按现有契约不产生 cell（也不写 warning，保持 measure.json 字节）。
            report_cell_failure(nullptr, "", "measure", cell_index, *outcome.measure_error);
            continue;
        }
        if (outcome.rests_error.has_value()) {
            report_cell_failure(&outcome.cell.rests->warnings, "rest_failed", "rests", cell_index,
                                *outcome.rests_error);
        }
        if (outcome.audit_error.has_value()) {
            report_cell_failure(&outcome.cell.audit->warnings, "audit_failed", "audit", cell_index,
                                *outcome.audit_error);
        }
        measure_result.cells.push_back(std::move(outcome.cell));
    }
    context.timings.add("measure_rests_sum", rests_total_ms);
    context.timings.add("measure_audit_sum", audit_total_ms);
    if (measure_result.cells.empty()) {
        return fail(
            common::make_error(ErrorCode::kMeasureFailed, "measure: no measure could be read"),
            run.json);
    }
    const MeasureCounts counts = count_measures(measure_result);
    int audit_candidates = 0;
    int audit_cells_with_candidates = 0;
    int audit_warnings = 0;
    for (const measure::MeasureCell& cell : measure_result.cells) {
        if (!cell.audit.has_value()) {
            continue;
        }
        const measure::CoverageAudit& audit = *cell.audit;
        audit_candidates += static_cast<int>(audit.candidates.size());
        audit_warnings += static_cast<int>(audit.warnings.size());
        if (!audit.candidates.empty()) {
            ++audit_cells_with_candidates;
        }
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
            auto rendered = write_page_review(context.purified, &skeleton, &measure_result,
                                              &context.staff_symbols, ReviewStage::kMeasure, stage,
                                              review_minimal(run) ? 1 : 0);
            if (!rendered) {
                record_review_failure(context, "measure", "write", rendered.error().message);
            } else {
                context.review_stats.total_ms += rendered.value().total_ms;
                context.review_stats.pages += rendered.value().pages;
                if (auto indexed =
                        update_review_index(context.review_index_root, run, context.song,
                                            review_stages_through(ReviewStage::kMeasure));
                    !indexed) {
                    record_review_failure(context, "measure", "index", indexed.error().message);
                }
            }
        }
    }
    const bool audit_skipped = !(run.dump || run.review);
    const Json summary =
        measure_summary(counts, static_cast<int>(failed_cells.size()), audit_candidates,
                        audit_cells_with_candidates, audit_warnings, audit_skipped);
    emit_event(run.json, "measure.done", summary);
    if (run.until == "write") {
        // 产品 write 路径：assemble_layout -> native GP5 编码（beat 由节奏层后填，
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
                  << " abstained=" << counts.abstained << " failures=" << failed_cells.size()
                  << "\n";
    }
    return exit_code;
}

// --until write 收尾：装配 -> native GP5 编码，写出 <out>/<song>.gp5 并暴露 lossy。
int run_write_stage(PipelineContext& context, const measure::MeasureResult& measures) {
    const RunOptions& run = context.run;
    const skeleton::SkeletonResult& skeleton = context.skeleton.value();
    const fs::path output_path = run.out / (context.song + ".gp5");

    // skeleton 不读 BPM/调弦/作者（outline §1.4），metadata 由 CLI 显式提供；
    // 缺项由 assemble 记 warning，不在这里编造。
    writers::WriterMetadata metadata;
    metadata.title = run.title.empty() ? context.song : run.title;
    metadata.artist = run.artist;
    metadata.tabber = run.tabber;
    metadata.tuning = run.tuning;
    metadata.tempo = run.tempo;
    metadata.fret_count = run.fret_count;
    metadata.clef_transpose = run.clef_transpose;
    emit_event(run.json, "write.started",
               Json{{"out", output_path.string()}, {"strict", run.strict}});

    auto staged =
        write_score(skeleton, measures, metadata, output_path, run.strict, context.staff_symbols);
    if (!staged) {
        return fail(staged.error(), run.json);
    }
    const writers::WriteResult& written = staged.value().write;
    // 最终产物是 .gp5：review 目录里也放一份，assessment/人工审核能直接打开成品。
    if (run.review) {
        const fs::path unit_dir = fs::path(context.review_root) / run.review_group / context.song;
        std::error_code ec;
        fs::create_directories(unit_dir, ec);
        const fs::path target = unit_dir / (context.song + ".gp5");
        ec.clear();
        fs::copy_file(fs::path(written.output_path), target, fs::copy_options::overwrite_existing,
                      ec);
        if (ec) {
            record_review_failure(context, "write", "copy",
                                  "cannot copy final gp5: " + ec.message());
        } else {
            std::vector<std::string> stages = review_stages_through(ReviewStage::kMeasure);
            stages.emplace_back("write");
            if (auto indexed =
                    update_review_index(context.review_index_root, run, context.song, stages);
                !indexed) {
                record_review_failure(context, "write", "index", indexed.error().message);
            }
        }
    }
    if (run.dump) {
        const DumpOptions writers_dump{context.dump_root / "writers", false, true};
        if (auto dumped = writers::dump(staged.value().layout.document, writers_dump); !dumped) {
            return fail(dumped.error(), run.json);
        }
        if (auto dumped = writers::dump_alignment(staged.value().layout, writers_dump); !dumped) {
            return fail(dumped.error(), run.json);
        }
    }

    // lossy_reasons 与 run.finished 同源：都是 [{code,message}] 数组（空数组也输出）。
    const Json lossy_reasons = lossy_reasons_json(written.lossy_reasons);
    Json data{{"out", written.output_path},   {"bytes", written.bytes},
              {"measures", written.measures}, {"incomplete_beats", written.incomplete_beats},
              {"lossy", written.lossy},       {"lossy_reasons", lossy_reasons}};
    if (!written.warnings.empty()) {
        data["warnings"] = written.warnings;
    }
    emit_event(run.json, "write.done", data);
    for (const std::string& warning : written.warnings) {
        std::cerr << "aiaomr: warning: " << warning << "\n";
    }
    for (const writers::LossyReason& reason : written.lossy_reasons) {
        std::cerr << "aiaomr: lossy: " << reason.code << ": " << reason.message << "\n";
    }
    if (!run.json) {
        std::cout << "write: out=" << written.output_path << " measures=" << written.measures
                  << " bytes=" << written.bytes << " incomplete_beats=" << written.incomplete_beats
                  << " lossy=" << (written.lossy ? "true" : "false") << "\n";
    }
    return finish_event(context, Json{{"song", context.song},
                                      {"until", "write"},
                                      {"out", written.output_path},
                                      {"measures", written.measures},
                                      {"incomplete_beats", written.incomplete_beats},
                                      {"lossy", written.lossy},
                                      {"lossy_reasons", lossy_reasons}});
}

} // namespace aiaomr::cli
