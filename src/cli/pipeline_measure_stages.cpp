#include "pipeline_stages.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "events.hpp"
#include "review_index.hpp"
#include "review_page.hpp"
#include "staff_stage.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::DumpOptions;
using common::ErrorCode;
using common::Json;

namespace {

// measure 层逐格结果的汇总计数；口径与 measure.json 的 summary 一致（事件/退出码用）。
struct MeasureCounts {
    int columns{0};
    int notes{0};
    int abstained{0};
    int rests{0};
};

MeasureCounts count_measures(const measure::MeasureResult& result) {
    MeasureCounts counts;
    for (const measure::MeasureData& data : result.measures) {
        counts.columns += static_cast<int>(data.columns.size());
        for (const measure::TabColumn& column : data.columns) {
            counts.notes += static_cast<int>(column.notes.size());
        }
        if (data.abstain.has_value()) {
            ++counts.abstained;
        }
    }
    for (const measure::RestData& data : result.rests) {
        counts.rests += static_cast<int>(data.rests.size());
    }
    return counts;
}

}  // namespace

// staff：符头先全部检出，再检符干（--until staff 到此为止）；产物留给 measure 读休止用。
std::optional<int> run_staff_stage(PipelineContext& context) {
    const RunOptions& run = context.run;
    const skeleton::SkeletonResult& skeleton = context.skeleton.value();

    if (run.until == "staff" || run.until == "measure") {
        ScopedTimer staff_timer(context.timings, "staff");
        StaffStageResult staff_stage = read_staff_stage(skeleton);
        context.staff_symbols = std::move(staff_stage.symbols);
        for (const measure::StaffSymbols& symbols : context.staff_symbols) {
            context.staff_by_index[symbols.index] = &symbols;
        }
        if (run.review) {
            const fs::path stage =
                fs::path(context.review_root) / run.review_group / context.song;
            const std::size_t review_pages = review_minimal(run) ? 1 : 0;
            write_page_review(context.purified, &skeleton, nullptr, &context.staff_symbols,
                              ReviewStage::kStaff, stage, review_pages);
            if (review_png_full(run) && run.measure_index >= 0) {
                for (const skeleton::MeasureCrop& crop : skeleton.measures) {
                    if (crop.index != run.measure_index) {
                        continue;
                    }
                    for (const measure::StaffSymbols& symbols : context.staff_symbols) {
                        if (symbols.index == crop.index) {
                            write_single_measure_review(
                                crop, symbols,
                                stage / ("measure_" + std::to_string(crop.index) +
                                         ".staff.review.png"));
                            break;
                        }
                    }
                }
            }
            update_review_index(context.review_root, run, context.song,
                                {"recognition", "purify", "skeleton", "staff"});
        }
        if (run.dump || run.review) {
            ScopedTimer dump_timer(context.timings, "dump");
            if (run.dump) {
                measure::dump_staff(context.staff_symbols,
                                    DumpOptions{context.dump_root / "staff", false, true});
            }
            if (run.review) {
                const fs::path stage =
                    fs::path(context.review_root) / run.review_group / context.song;
                measure::dump_staff(context.staff_symbols,
                                    DumpOptions{stage / "json", false, true});
            }
        }
        int notehead_count = 0;
        int stem_count = 0;
        int beam_count = 0;
        int flag_count = 0;
        for (const measure::StaffSymbols& symbols : context.staff_symbols) {
            notehead_count += static_cast<int>(symbols.noteheads.size());
            stem_count += static_cast<int>(symbols.stems.size());
            beam_count += static_cast<int>(symbols.beams.size());
            flag_count += static_cast<int>(symbols.flags.size());
        }
        // 子步骤耗时：只统计读图本身（review 渲染不在 cell_ms 里）。
        measure::StaffSymbolTimings staff_sums;
        measure::StaffSymbolCounts staff_counts;
        for (const measure::StaffSymbols& symbols : context.staff_symbols) {
            staff_sums.preprocess += symbols.timings.preprocess;
            staff_sums.prefilter += symbols.timings.prefilter;
            staff_sums.template_solid += symbols.timings.template_solid;
            staff_sums.template_hollow_small += symbols.timings.template_hollow_small;
            staff_sums.template_hollow_large += symbols.timings.template_hollow_large;
            staff_sums.candidates += symbols.timings.candidates;
            staff_sums.postprocess += symbols.timings.postprocess;
            staff_sums.stems += symbols.timings.stems;
            staff_sums.beams += symbols.timings.beams;
            staff_sums.flags += symbols.timings.flags;
            staff_counts.thresholded += symbols.counts.thresholded;
            staff_counts.local_max += symbols.counts.local_max;
            staff_counts.verified += symbols.counts.verified;
            staff_counts.hollow_checked += symbols.counts.hollow_checked;
        }
        const auto tenth = [](double value) {
            return std::lround(value * 10.0) / 10.0;
        };
        emit_event(run.json, "staff.done",
                   Json{{"cells", context.staff_symbols.size()},
                        {"noteheads", notehead_count},
                        {"stems", stem_count},
                        {"beams", beam_count},
                        {"flags", flag_count},
                        {"timings_ms",
                         Json{{"preprocess", tenth(staff_sums.preprocess)},
                              {"prefilter", tenth(staff_sums.prefilter)},
                              {"template_solid", tenth(staff_sums.template_solid)},
                              {"template_hollow_small", tenth(staff_sums.template_hollow_small)},
                              {"template_hollow_large", tenth(staff_sums.template_hollow_large)},
                              {"candidates", tenth(staff_sums.candidates)},
                              {"postprocess", tenth(staff_sums.postprocess)},
                              {"stems", tenth(staff_sums.stems)},
                              {"beams", tenth(staff_sums.beams)},
                              {"flags", tenth(staff_sums.flags)}}},
                        {"counts",
                         Json{{"thresholded", staff_counts.thresholded},
                              {"local_max", staff_counts.local_max},
                              {"verified", staff_counts.verified},
                              {"hollow_checked", staff_counts.hollow_checked}}},
                        {"cells_ms", to_json(summarize(staff_stage.cell_ms))}});
    }
    if (run.until == "staff") {
        finish_event(context, Json{{"song", context.song}, {"until", "staff"}});
        if (!run.json) {
            std::cout << "staff: cells=" << context.staff_symbols.size() << "\n";
        }
        return 0;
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
    // AI 审核不在 M3 接线（计划 §0/§3）：配置写 true 也只记 warning，不调 AI。
    measure_options.enable_ai_review = false;
    auto rest_options_result = measure::load_rest_options(context.config);
    if (!rest_options_result) {
        return fail(rest_options_result.error(), run.json);
    }
    measure::RestOptions rest_options = rest_options_result.take();
    emit_event(run.json, "measure.started", Json{{"cells", skeleton.measures.size()}});
    measure::MeasureResult measure_result;
    measure_result.measures.reserve(skeleton.measures.size());
    measure_result.rests.reserve(skeleton.measures.size());
    measure_result.audits.reserve(skeleton.measures.size());
    // 残差墨迹覆盖审计（运行时自检）：只报告，不参与识别；供 dump/review/assessment 观测。
    const measure::AuditOptions audit_options;
    std::vector<int> failed_cells;
    failed_cells.reserve(skeleton.measures.size());
    // 逐格耗时用于判断 measure 是“格子多”还是“单格贵”；只统计真正读图的格子。
    std::vector<double> cell_ms;
    cell_ms.reserve(skeleton.measures.size());
    ScopedTimer measure_timer(context.timings, "measure");
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        measure::MeasureData data;
        if (crop.multi_rest_count > 1) {
            // 输入契约禁读多小节字段：TAB-only 阶段只给空 columns（不标 abstain、不复制裁片）。
            data.index = crop.index;
        } else if (skeleton.meta.string_count <= 0) {
            // 没有 TAB 行的谱面（如 staff+staff）：TAB 读数不在本谱范围内，跳过而不是弃权。
            data.index = crop.index;
            data.warnings.push_back(
                {"tab_row_missing", "no TAB row in measure crop", std::nullopt});
        } else {
            measure::MeasureContext measure_context;
            measure_context.strings = skeleton.meta.string_count;
            measure_context.video_scale =
                context.profiles.front().cls == recognition::InputClass::kV;
            measure_context.time_beats = crop.time_beats;
            measure_context.time_beat_type = crop.time_beat_type;
            const auto cell_start = std::chrono::steady_clock::now();
            auto measure_data = measure::read_measure(crop, measure_context, measure_options);
            cell_ms.push_back(elapsed_ms(cell_start));
            if (!measure_data) {
                // 单格失败不阻塞整曲（计划 §3：全部不可读才 fatal）；stderr 记录原因。
                failed_cells.push_back(crop.index);
                std::cerr << "aiaomr: measure: cell " << crop.index << ": "
                          << common::error_code_name(measure_data.error().code) << ": "
                          << measure_data.error().message << "\n";
                continue;
            }
            data = measure_data.take();
        }
        measure::RestData rest_data;
        rest_data.index = data.index;
        if (crop.multi_rest_count <= 1) {
            const auto symbol_it = context.staff_by_index.find(crop.index);
            const measure::StaffSymbols* symbols =
                symbol_it == context.staff_by_index.end() ? nullptr : symbol_it->second;
            auto rests = measure::read_rests(crop, data, rest_options, symbols);
            if (rests) {
                rest_data = rests.take();
            } else {
                rest_data.warnings.push_back(
                    {"rest_failed", rests.error().message, std::nullopt});
                std::cerr << "aiaomr: rests: cell " << crop.index << ": "
                          << common::error_code_name(rests.error().code) << ": "
                          << rests.error().message << "\n";
            }
        }
        measure_result.measures.push_back(std::move(data));
        measure_result.rests.push_back(std::move(rest_data));
        // 逐格残差审计：多小节休止格按契约不读 staff/TAB，直接记 skipped（cell1 这类不当漏检）。
        measure::CoverageAudit audit;
        audit.index = crop.index;
        if (crop.multi_rest_count > 1) {
            audit.warnings.push_back({"audit_skipped_multi_rest",
                                      "multi-rest cell: staff/TAB not read by contract",
                                      std::nullopt});
        } else {
            static const measure::StaffSymbols kEmptySymbols;
            const auto symbol_it = context.staff_by_index.find(crop.index);
            const measure::StaffSymbols* symbols =
                symbol_it == context.staff_by_index.end() ? &kEmptySymbols
                                                          : symbol_it->second;
            auto audit_result =
                measure::audit_measure(crop, measure_result.measures.back(),
                                       measure_result.rests.back(), *symbols, audit_options);
            if (audit_result) {
                audit = audit_result.take();
            } else {
                audit.warnings.push_back({"audit_failed", audit_result.error().message,
                                          std::nullopt});
            }
        }
        measure_result.audits.push_back(std::move(audit));
    }
    measure_timer.stop();
    if (measure_result.measures.empty()) {
        return fail(common::make_error(ErrorCode::kMeasureFailed,
                                       "measure: no measure could be read"),
                    run.json);
    }
    const MeasureCounts counts = count_measures(measure_result);
    int audit_candidates = 0;
    int audit_cells_with_candidates = 0;
    int audit_warnings = 0;
    for (const measure::CoverageAudit& audit : measure_result.audits) {
        audit_candidates += static_cast<int>(audit.candidates.size());
        audit_warnings += static_cast<int>(audit.warnings.size());
        if (!audit.candidates.empty()) {
            ++audit_cells_with_candidates;
        }
    }
    if (run.dump || run.review) {
        ScopedTimer dump_timer(context.timings, "dump");
        if (run.dump) {
            const fs::path stage = context.dump_root / "measure";
            measure::dump(measure_result, DumpOptions{stage, false, true});
            measure::dump_rests(measure_result, DumpOptions{stage, false, true},
                                "with_templates");
            measure::dump_audits(measure_result.audits, DumpOptions{stage, false, true});
        }
        if (run.review) {
            const fs::path stage =
                fs::path(context.review_root) / run.review_group / context.song;
            measure::dump(measure_result, DumpOptions{stage / "json", false, true});
            measure::dump_rests(measure_result, DumpOptions{stage / "json", false, true},
                                "with_templates");
            write_page_review(context.purified, &skeleton, &measure_result,
                              &context.staff_symbols, ReviewStage::kMeasure, stage,
                              review_minimal(run) ? 1 : 0);
            update_review_index(context.review_root, run, context.song,
                                {"recognition", "purify", "skeleton", "measure"});
        }
    }
    emit_event(run.json, "measure.done",
               Json{{"cells", measure_result.measures.size()},
                    {"columns", counts.columns},
                    {"notes", counts.notes},
                    {"rests", counts.rests},
                    {"abstained", counts.abstained},
                    {"failures", failed_cells.size()},
                    {"audit_cells_with_candidates", audit_cells_with_candidates},
                    {"audit_candidates", audit_candidates},
                    {"audit_warnings", audit_warnings}});
    finish_event(context, Json{{"song", context.song},
                               {"until", "measure"},
                               {"cells", measure_result.measures.size()},
                               {"columns", counts.columns},
                               {"notes", counts.notes},
                               {"rests", counts.rests},
                               {"abstained", counts.abstained},
                               {"failures", failed_cells.size()},
                               {"audit_cells_with_candidates", audit_cells_with_candidates},
                               {"audit_candidates", audit_candidates},
                               {"measure_cell_ms", to_json(summarize(cell_ms))}});
    if (!run.json) {
        std::cout << "measure: cells=" << measure_result.measures.size()
                  << " columns=" << counts.columns << " notes=" << counts.notes
                  << " rests=" << counts.rests << " abstained=" << counts.abstained
                  << " failures=" << failed_cells.size() << "\n";
    }
    return 0;
}

}  // namespace aiaomr::cli
