#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/row_spec.hpp"

namespace aiaomr::skeleton::detail {
namespace {

using common::Instrument;
using common::RowKind;

common::Error target_error(std::string code, std::string message) {
    return common::make_error(common::ErrorCode::kSkeletonFailed,
                              std::move(code) + ": " + std::move(message));
}

std::string at_text(int page_index, int system_index) {
    return "page " + std::to_string(page_index + 1) + " system " + std::to_string(system_index);
}

Clef header_clef(const SystemHeader& header, int row_index) {
    for (const RowHeader& row : header.rows) {
        if (row.row_index == row_index)
            return row.clef;
    }
    return Clef::kUnknown;
}

// 目标必须是 bass：instrument 显式 bass 或省略（省略=默认 bass）。
bool bass_or_omitted(Instrument instrument) {
    return instrument == Instrument::kBass || instrument == Instrument::kUnknown;
}

} // namespace

common::Result<void> assign_system_tracks(SystemCore& core, const SystemHeader& header,
                                          TargetState& state, SkeletonResult& result,
                                          int system_index, int page_index) {
    const std::string at = at_text(page_index, system_index);
    std::vector<int> staff_rows;
    int tab_row = -1;
    int tab_count = 0;
    int explicit_target = -1;
    int explicit_count = 0;
    for (int index = 0; index < static_cast<int>(core.rows.size()); ++index) {
        const SystemRow& row = core.rows[static_cast<std::size_t>(index)];
        if (row.target && row.kind != RowKind::kStaff) {
            return target_error("target_not_bass",
                                at + ": explicit target '*' must be on a kept staff row");
        }
        if (row.kind == RowKind::kStaff) {
            staff_rows.push_back(index);
            if (row.target) {
                explicit_target = index;
                ++explicit_count;
            }
        } else if (row.kind == RowKind::kTab) {
            ++tab_count;
            tab_row = index;
        }
    }
    if (tab_count > 1) {
        return target_error("multiple_tab_rows", at + ": " + std::to_string(tab_count) +
                                                     " kept TAB rows; at most one TAB per system");
    }
    if (explicit_count > 1) {
        return target_error("target_ambiguous",
                            at + ": " + std::to_string(explicit_count) +
                                " explicit '*' targets; at most one per system");
    }
    const bool single_staff = staff_rows.size() == 1;
    const auto clef_of = [&header](int row_index) { return header_clef(header, row_index); };

    int target_row = -1;
    bool legacy_clef_unknown = false;
    if (tab_count == 1) {
        // TAB 上方最近的 kept staff（行序自上而下）。
        int nearest = -1;
        for (const int index : staff_rows) {
            if (index < tab_row)
                nearest = index;
        }
        if (nearest < 0) {
            return target_error("target_unknown", at + ": no kept staff above TAB row");
        }
        if (explicit_count == 1 && explicit_target != nearest) {
            return target_error("target_not_nearest",
                                at + ": explicit target is not the kept staff immediately above "
                                     "TAB");
        }
        const SystemRow& row = core.rows[static_cast<std::size_t>(nearest)];
        if (!bass_or_omitted(row.instrument)) {
            return target_error("target_not_bass",
                                at + ": target staff has instrument '" +
                                    std::string(common::instrument_name(row.instrument)) +
                                    "' (must be bass or omitted)");
        }
        const Clef clef = clef_of(nearest);
        if (clef == Clef::kBass) {
            target_row = nearest;
        } else if (clef == Clef::kUnknown && single_staff) {
            target_row = nearest;
            legacy_clef_unknown = true;
        } else {
            return target_error("target_unknown", at + ": target staff clef is not bass");
        }
    } else {
        if (staff_rows.empty()) {
            return target_error("target_unknown", at + ": no kept staff rows");
        }
        if (explicit_count == 1) {
            const SystemRow& row = core.rows[static_cast<std::size_t>(explicit_target)];
            if (!bass_or_omitted(row.instrument)) {
                return target_error("target_not_bass",
                                    at + ": explicit target has instrument '" +
                                        std::string(common::instrument_name(row.instrument)) +
                                        "' (must be bass or omitted)");
            }
            const Clef clef = clef_of(explicit_target);
            if (clef == Clef::kBass) {
                target_row = explicit_target;
            } else if (clef == Clef::kUnknown && single_staff) {
                target_row = explicit_target;
                legacy_clef_unknown = true;
            } else {
                return target_error("target_unknown", at + ": explicit target clef is not bass");
            }
        } else {
            std::vector<int> candidates;
            for (const int index : staff_rows) {
                const SystemRow& row = core.rows[static_cast<std::size_t>(index)];
                if (bass_or_omitted(row.instrument) && clef_of(index) == Clef::kBass) {
                    candidates.push_back(index);
                }
            }
            if (candidates.size() == 1) {
                target_row = candidates.front();
            } else if (candidates.size() > 1) {
                return target_error("target_ambiguous",
                                    at + ": " + std::to_string(candidates.size()) +
                                        " kept bass staff rows; give explicit '*' target");
            } else if (single_staff) {
                // 旧兼容：系统唯一 kept staff 且 clef unknown → 选它 + warning。
                const SystemRow& row = core.rows[static_cast<std::size_t>(staff_rows.front())];
                if (bass_or_omitted(row.instrument) &&
                    clef_of(staff_rows.front()) == Clef::kUnknown) {
                    target_row = staff_rows.front();
                    legacy_clef_unknown = true;
                }
            }
            if (target_row < 0) {
                return target_error("target_unknown",
                                    at + ": no kept bass staff row (clef bass + instrument bass "
                                         "or omitted)");
            }
        }
    }

    if (legacy_clef_unknown) {
        result.warnings.push_back(
            {"target_clef_unknown_legacy",
             at + ": single kept staff has unknown clef; selected as target (legacy "
                  "compatibility)",
             std::nullopt});
    }
    if (core.rows[static_cast<std::size_t>(target_row)].instrument == Instrument::kUnknown) {
        core.rows[static_cast<std::size_t>(target_row)].instrument = Instrument::kBass;
    }

    // 轨道默认分组用 common::resolve_track_layout（与 T10/T13 单源）；行序不变。
    common::SystemRowPattern pattern;
    for (int index = 0; index < static_cast<int>(core.rows.size()); ++index) {
        const SystemRow& row = core.rows[static_cast<std::size_t>(index)];
        common::RowSpec spec;
        spec.kind = row.kind;
        spec.instrument = row.instrument;
        if (!row.track.empty())
            spec.track = row.track;
        spec.disposition = common::RowDisposition::kKeep;
        spec.target = index == target_row;
        spec.transpose_semitones = row.transpose_semitones;
        pattern.rows.push_back(std::move(spec));
    }
    auto resolved = common::resolve_track_layout(pattern);
    if (!resolved) {
        return target_error("track_layout_invalid", at + ": " + resolved.error().message);
    }
    for (const common::TrackLayout::Track& track : resolved.value().tracks) {
        for (std::size_t staff = 0; staff < track.row_indices.size(); ++staff) {
            SystemRow& row = core.rows[track.row_indices[staff]];
            row.track = track.id;
            row.staff = static_cast<int>(staff);
            row.instrument = track.instrument;
            row.transpose_semitones = track.transpose_semitones;
            row.target = track.row_indices[staff] == static_cast<std::size_t>(target_row);
        }
    }

    const common::TrackId target_track = core.rows[static_cast<std::size_t>(target_row)].track;
    const int target_staff = core.rows[static_cast<std::size_t>(target_row)].staff;
    for (SystemRow& row : core.rows) {
        if (row.kind == RowKind::kTab) {
            // TAB 属于目标轨/目标 staff 的表示行，不新建 Staff（T18A 只按 kind==staff 去重）。
            row.track = target_track;
            row.staff = target_staff;
            row.instrument = core.rows[static_cast<std::size_t>(target_row)].instrument;
            row.transpose_semitones =
                core.rows[static_cast<std::size_t>(target_row)].transpose_semitones;
            row.target = false;
        } else if (row.kind == RowKind::kNumber) {
            row.track.clear();
            row.staff = 0;
            row.instrument = Instrument::kUnknown;
            row.transpose_semitones.reset();
            row.target = false;
        }
    }

    if (state.target_track.has_value() && *state.target_track != target_track) {
        return target_error("target_track_conflict", at + ": target track '" + target_track +
                                                         "' differs from earlier systems' '" +
                                                         *state.target_track + "'");
    }
    if (state.target_staff.has_value() && *state.target_staff != target_staff) {
        return target_error("target_track_conflict", at + ": target staff index " +
                                                         std::to_string(target_staff) +
                                                         " differs from earlier systems' " +
                                                         std::to_string(*state.target_staff));
    }
    std::vector<TrackStaffShape> shapes;
    shapes.reserve(resolved.value().tracks.size());
    for (const common::TrackLayout::Track& track : resolved.value().tracks) {
        TrackStaffShape shape;
        shape.id = track.id;
        for (std::size_t staff = 0; staff < track.row_indices.size(); ++staff) {
            shape.staves.emplace_back(track.instrument, track.transpose_semitones);
        }
        shapes.push_back(std::move(shape));
    }
    for (const TrackStaffShape& shape : shapes) {
        const auto existing = std::find_if(
            state.tracks.begin(), state.tracks.end(),
            [&shape](const TrackStaffShape& candidate) { return candidate.id == shape.id; });
        if (existing == state.tracks.end()) {
            state.tracks.push_back(shape);
            continue;
        }
        if (!(*existing == shape)) {
            return target_error("track_staff_layout_mismatch",
                                at + ": track '" + shape.id +
                                    "' kept-staff layout differs from earlier systems");
        }
    }
    state.target_track = target_track;
    state.target_staff = target_staff;
    result.meta.target_track = target_track;
    result.meta.target_staff = target_staff;
    return {};
}

} // namespace aiaomr::skeleton::detail
