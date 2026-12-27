#include "write_stage.hpp"

#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "../core/events.hpp"
#include "../review/review_index.hpp"

namespace aiaomr::cli {
using common::ErrorCode;
using common::Json;
using common::Result;

namespace {

std::string track_list_text(const std::vector<common::TrackId>& ids) {
    std::string text;
    for (const common::TrackId& id : ids) {
        if (!text.empty()) {
            text += ",";
        }
        text += id;
    }
    return text;
}

} // namespace

// --write-tracks 语义映射（T19B）：target=空（旧默认目标单轨路径，不触发显式选择校验）；
// all=文档全部轨（文档顺序）；ids=显式列表（未知 id/空列表报 E_WRITE，不自动补 target）。
Result<std::vector<common::TrackId>> resolve_write_tracks(const WriteTrackSelection& selection,
                                                          const assemble::ScoreDocument& document) {
    if (selection.mode == WriteTracksMode::kTarget) {
        return std::vector<common::TrackId>{};
    }
    std::vector<common::TrackId> available;
    available.reserve(document.tracks.size());
    for (const assemble::Track& track : document.tracks) {
        available.push_back(track.header.id);
    }
    if (selection.mode == WriteTracksMode::kAll) {
        if (available.empty()) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "write_tracks: all requested but document has no tracks");
        }
        return available;
    }
    std::vector<common::TrackId> selected;
    if (selection.track_ids.empty()) {
        return common::make_error(ErrorCode::kWriteFailed,
                                  "write_tracks: explicit track list is empty");
    }
    selected.reserve(selection.track_ids.size());
    for (const std::string& id : selection.track_ids) {
        bool found = false;
        for (const common::TrackId& candidate : available) {
            if (candidate == id) {
                found = true;
                break;
            }
        }
        if (!found) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "write_tracks: unknown track id '" + id +
                                          "' (available: " + track_list_text(available) + ")");
        }
        selected.push_back(id);
    }
    return selected;
}

Result<WriteStageOutput> write_score(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const assemble::WriterMetadata& metadata,
                                     const std::filesystem::path& output_path, bool strict,
                                     const std::vector<measure::StaffSymbols>& staff_symbols,
                                     const std::vector<measure::StaffRowSymbols>& staff_rows,
                                     const WriteTrackSelection& write_tracks) {
    // 两条路径共用同一装配结果：target 保持空 options.tracks（默认 target 语义），
    // all/ids 在装配得到 canonical track 列表后解析为显式 tracks；writers::write_score(layout)
    // 负责合并装配 lossy/warnings、strict 判定与写出，与 skeleton 重载是同一实现。
    auto assembled =
        assemble::assemble_layout(skeleton, measures, metadata, staff_symbols, staff_rows);
    if (!assembled) {
        return assembled.error();
    }
    WriteStageOutput output;
    output.layout = assembled.take();
    writers::WriteOptions options;
    options.strict = strict;
    if (write_tracks.mode != WriteTracksMode::kTarget) {
        auto selected = resolve_write_tracks(write_tracks, output.layout.document);
        if (!selected) {
            return selected.error();
        }
        options.tracks = selected.take();
    }
    auto written = writers::write_score(output.layout, output_path, options);
    if (!written) {
        return written.error();
    }
    output.write = written.take();
    return output;
}

// --until write 收尾：装配 -> native GP7 编码，写出 <out>/<song>.gp 并暴露 lossy。
int run_write_stage(PipelineContext& context, const measure::MeasureResult& measures) {
    const RunOptions& run = context.run;
    const skeleton::SkeletonResult& skeleton = context.skeleton.value();
    const std::filesystem::path output_path = run.out / (context.song + ".gp");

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
        const std::filesystem::path xml_path = run.out / (context.song + ".musicxml");
        auto xml_written =
            writers::write_musicxml(staged.value().layout.document, xml_path, xml_options);
        if (!xml_written) {
            return fail(xml_written.error(), run.json);
        }
        musicxml_written = xml_written.take();
    }
    // 最终产物是 .gp：review 目录里也放一份，assessment/人工审核能直接打开成品。
    if (run.review) {
        const std::filesystem::path unit_dir =
            std::filesystem::path(context.review_root) / run.review_group / context.song;
        std::error_code ec;
        std::filesystem::create_directories(unit_dir, ec);
        const std::filesystem::path target = unit_dir / (context.song + ".gp");
        ec.clear();
        std::filesystem::copy_file(std::filesystem::path(written.output_path), target,
                                   std::filesystem::copy_options::overwrite_existing, ec);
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
        const common::DumpOptions writers_dump{context.dump_root / "writers", false, true};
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
