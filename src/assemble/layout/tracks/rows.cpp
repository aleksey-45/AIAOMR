#include "rows.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/pitch.hpp"
#include "../rhythm.hpp"

namespace aiaomr::assemble::detail {
namespace {

struct EffectiveRow {
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    std::optional<KeySignature> key;
};

struct StaffCurve {
    EffectiveRow initial;
    std::vector<skeleton::ClefChange> clef_changes;
    std::vector<KeyChange> key_changes;
    std::map<int, EffectiveRow> effective; // display index -> effective written clef/key
};

std::size_t track_index_of(const ScoreDocument& document, const common::TrackId& id) {
    for (std::size_t index = 0; index < document.tracks.size(); ++index) {
        if (document.tracks[index].header.id == id) {
            return index;
        }
    }
    return static_cast<std::size_t>(-1);
}

} // namespace

common::Result<void>
apply_staff_rows(const skeleton::SkeletonResult& skeleton,
                 const std::vector<measure::StaffRowSymbols>& staff_rows,
                 const std::map<int, const measure::MeasureData*>& data_by_index,
                 ScoreDocument& document) {
    using common::ErrorCode;
    if (staff_rows.empty()) {
        return {};
    }
    using RowMap = std::map<int, const measure::StaffRowSymbols*>;
    std::map<std::pair<common::TrackId, int>, RowMap> rows_by_key;
    std::vector<std::pair<std::size_t, int>> key_order;
    for (const measure::StaffRowSymbols& row : staff_rows) {
        if (row.target) {
            continue; // 目标行：目标链（T16/T18B）为准
        }
        const std::size_t track_index = track_index_of(document, row.track);
        if (track_index == static_cast<std::size_t>(-1)) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "staff_rows: 未知 track '" + row.track + "'");
        }
        const Track& track = document.tracks[track_index];
        if (row.staff < 0 || row.staff >= static_cast<int>(track.staves.size())) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "staff_rows: track '" + row.track + "' staff " +
                                          std::to_string(row.staff) + " 越界");
        }
        const auto key = std::make_pair(row.track, row.staff);
        if (rows_by_key.find(key) == rows_by_key.end()) {
            key_order.push_back({track_index, row.staff});
        }
        rows_by_key[key][row.index] = &row;
    }

    for (const auto& [track_index, staff_index] : key_order) {
        Track& track = document.tracks[track_index];
        const auto row_key = std::make_pair(track.header.id, staff_index);
        const RowMap& cells = rows_by_key[row_key];
        Staff& staff = track.staves[static_cast<std::size_t>(staff_index)];
        StaffCurve curve;
        curve.initial.clef = staff.clef;
        curve.initial.key = staff.key;
        EffectiveRow current = curve.initial;
        // T23 逐格 effective（StaffRowSymbols 透传 MeasureRow 生效值）：
        // clef 直接取生效值（unknown 也是真值）；key_explicit=true 为已知，false=unknown；
        // 只在与当前生效值不同时产 change；绝不读 global meta.clef/key。
        for (const skeleton::MeasureCrop& crop : skeleton.measures) {
            const auto row_it = cells.find(crop.index);
            if (row_it != cells.end() && row_it->second != nullptr) {
                const measure::StaffRowSymbols& row = *row_it->second;
                if (row.clef != current.clef) {
                    curve.clef_changes.push_back(skeleton::ClefChange{crop.index, row.clef});
                    current.clef = row.clef;
                }
                const std::optional<KeySignature> key =
                    row.key_explicit
                        ? std::optional<KeySignature>{KeySignature{row.key_fifths, true}}
                        : std::nullopt;
                const bool same_key = key.has_value() == current.key.has_value() &&
                                      (!key.has_value() || *key == *current.key);
                if (!same_key) {
                    curve.key_changes.push_back(KeyChange{
                        crop.index,
                        key.has_value() ? std::optional<int>{key->fifths} : std::nullopt, true});
                    current.key = key;
                }
            }
            curve.effective[crop.index] = current;
        }
        staff.clef = curve.initial.clef;
        staff.key = curve.initial.key;
        staff.clef_changes = std::move(curve.clef_changes);
        staff.key_changes = std::move(curve.key_changes);

        // 写谱 clef/key 更新进 StaffMeasure（present 且该 staff 位置存在）。
        for (std::size_t index = 0; index < document.measures.size(); ++index) {
            TrackMeasure& measure = track.measures[index];
            if (!measure.present || staff_index >= static_cast<int>(measure.staves.size())) {
                continue;
            }
            const int display = document.measures[index].source_index > 0
                                    ? document.measures[index].source_index
                                    : static_cast<int>(index) + 1;
            const auto effective = curve.effective.find(display);
            if (effective != curve.effective.end()) {
                StaffMeasure& content = measure.staves[static_cast<std::size_t>(staff_index)];
                content.clef = effective->second.clef;
                content.key = effective->second.key;
            }
        }

        // staff-only rhythm（无 TAB；written pitch；rests crop.image 帧；每行独立 tie 链）。
        std::map<int, RowPitchContext> pitch_by_display;
        for (const auto& [display, effective] : curve.effective) {
            pitch_by_display[display] = RowPitchContext{
                effective.clef, effective.key.has_value() ? effective.key->fifths : 0};
        }
        const RowRhythm rhythm =
            build_staff_row_rhythm(skeleton, cells, data_by_index, pitch_by_display);
        for (std::size_t index = 0; index < document.measures.size(); ++index) {
            TrackMeasure& measure = track.measures[index];
            if (!measure.present || staff_index >= static_cast<int>(measure.staves.size())) {
                continue;
            }
            const int display = document.measures[index].source_index > 0
                                    ? document.measures[index].source_index
                                    : static_cast<int>(index) + 1;
            StaffMeasure& content = measure.staves[static_cast<std::size_t>(staff_index)];
            const auto beats = rhythm.beats_by_display.find(display);
            if (beats == rhythm.beats_by_display.end()) {
                continue; // 无行/未读出：保留 present 空占位（T17 failures 另行报告）
            }
            content.beats = beats->second;
            for (Beat& beat : content.beats) {
                for (Note& note : beat.notes) {
                    note.staff = staff_index;
                }
            }
            const auto slurs = rhythm.slurs_by_display.find(display);
            if (slurs != rhythm.slurs_by_display.end()) {
                content.slurs = slurs->second;
            }
        }
    }
    return {};
}

} // namespace aiaomr::assemble::detail
