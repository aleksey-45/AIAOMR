#include "track_select.hpp"

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "aiaomr/common/instrument.hpp"

namespace aiaomr::writers::detail {

using common::ErrorCode;

std::optional<int> resolve_program(const assemble::TrackHeader& header) {
    if (header.program.has_value()) {
        return header.program;
    }
    return common::default_program(header.instrument);
}

common::Result<std::vector<const assemble::Track*>>
resolve_write_tracks(const assemble::ScoreDocument& document,
                     std::span<const common::TrackId> write_tracks) {
    std::vector<const assemble::Track*> selected;
    if (document.tracks.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, "canonical: tracks 为空");
    }
    const auto find_track = [&document](const common::TrackId& id) -> const assemble::Track* {
        for (const assemble::Track& track : document.tracks) {
            if (track.header.id == id) {
                return &track;
            }
        }
        return nullptr;
    };
    if (write_tracks.empty()) {
        if (!document.target.has_value()) {
            return common::make_error(ErrorCode::kWriteFailed, "canonical: target 缺失");
        }
        const assemble::Track* target = find_track(document.target->track);
        if (target == nullptr) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "target track '" + document.target->track + "' 不存在");
        }
        selected.push_back(target);
        return selected;
    }
    std::set<common::TrackId> seen;
    for (const common::TrackId& id : write_tracks) {
        if (!seen.insert(id).second) {
            continue;
        }
        const assemble::Track* track = find_track(id);
        if (track == nullptr) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "write_tracks: 未知 track '" + id + "'");
        }
        selected.push_back(track);
    }
    return selected;
}

} // namespace aiaomr::writers::detail
