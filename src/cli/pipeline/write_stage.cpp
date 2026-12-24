#include "write_stage.hpp"

#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::cli {
using common::ErrorCode;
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

} // namespace aiaomr::cli
