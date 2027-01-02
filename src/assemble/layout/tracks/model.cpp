#include "model.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/pitch.hpp"
#include "../rhythm.hpp"

namespace aiaomr::assemble::detail {
namespace {

bool any_crop_rows(const skeleton::SkeletonResult& skeleton) {
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        if (!crop.rows.empty()) {
            return true;
        }
    }
    return false;
}

const skeleton::SystemRow* first_target_row(const skeleton::SkeletonResult& skeleton) {
    for (const skeleton::SystemLayout& system : skeleton.meta.systems) {
        for (const skeleton::SystemRow& row : system.rows) {
            if (row.kind == skeleton::RowKind::kStaff && row.target) {
                return &row;
            }
        }
    }
    return nullptr;
}

const skeleton::SystemLayout* find_system(const skeleton::ScoreMeta& meta, int index) {
    for (const skeleton::SystemLayout& system : meta.systems) {
        if (system.index == index) {
            return &system;
        }
    }
    return nullptr;
}

struct TrackInfo {
    common::TrackId id;
    common::Instrument instrument{common::Instrument::kUnknown};
    int transpose_semitones{0};
    std::vector<Staff> staves;
};

TrackInfo* find_track(std::vector<TrackInfo>& infos, const common::TrackId& id) {
    for (TrackInfo& info : infos) {
        if (info.id == id) {
            return &info;
        }
    }
    return nullptr;
}

std::optional<int> resolved_transpose(const skeleton::SystemRow& row) {
    if (row.transpose_semitones.has_value()) {
        return *row.transpose_semitones;
    }
    return common::resolve_transpose_semitones(row.instrument, std::nullopt);
}

TargetStaffCell cell_from_row(const skeleton::Clef& clef, int key_fifths, bool key_explicit) {
    TargetStaffCell cell;
    cell.clef = clef;
    if (key_explicit) {
        cell.key = KeySignature{key_fifths, true};
    }
    return cell;
}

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

TargetStaffMeta resolve_target_meta(const skeleton::SkeletonResult& skeleton) {
    TargetStaffMeta meta;
    meta.track = skeleton.meta.target_track.value_or("bass");
    meta.staff = skeleton.meta.target_staff.value_or(0);
    meta.transpose_semitones = -12;
    const skeleton::SystemRow* first = first_target_row(skeleton);
    if (first != nullptr) {
        if (!first->track.empty()) {
            meta.track = first->track;
        }
        meta.staff = first->staff;
        if (first->transpose_semitones.has_value()) {
            meta.transpose_semitones = *first->transpose_semitones;
        } else if (const auto resolved = resolved_transpose(*first); resolved.has_value()) {
            meta.transpose_semitones = *resolved;
        }
    }
    if (meta.track.empty()) {
        meta.track = "bass";
    }
    if (!any_crop_rows(skeleton)) {
        // 旧单 staff+TAB / 合成旧文档：目标即首行；沿用旧全局 meta 的 effective 曲线。
        meta.legacy_curves = true;
        meta.clef = skeleton.meta.clef;
        meta.key_fifths = skeleton.meta.key.has_value() ? skeleton.meta.key->fifths : 0;
        return meta;
    }
    // 多行路径：目标行首系统初始 header 证据；不读全局 meta.clef/key（T23 前无变化曲线）。
    meta.legacy_curves = false;
    // T23 生效值（crop.rows 的 MeasureRow effective；unknown 为真值，不猜 0）。缺行时退回
    // 系统行生效值/首目标行。
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const skeleton::MeasureRow* target = nullptr;
        for (const skeleton::MeasureRow& row : crop.rows) {
            if (row.kind == skeleton::RowKind::kStaff && !row.track.empty() &&
                row.track == meta.track && row.staff == meta.staff) {
                target = &row;
                break;
            }
        }
        if (target != nullptr) {
            meta.effective[crop.index] =
                cell_from_row(target->clef, target->key_fifths, target->key_explicit);
            continue;
        }
        if (const skeleton::SystemLayout* system = find_system(skeleton.meta, crop.system)) {
            for (const skeleton::SystemRow& row : system->rows) {
                if (row.kind == skeleton::RowKind::kStaff && row.track == meta.track &&
                    row.staff == meta.staff) {
                    meta.effective[crop.index] =
                        cell_from_row(row.clef, row.key_fifths, row.key_explicit);
                    break;
                }
            }
        }
    }
    if (!meta.effective.empty()) {
        const TargetStaffCell& first_cell = meta.effective.begin()->second;
        meta.clef = first_cell.clef;
        meta.key_fifths = first_cell.key.has_value() ? first_cell.key->fifths : 0;
    } else if (first != nullptr) {
        meta.clef = first->clef;
        meta.key_fifths = first->key_explicit ? first->key_fifths : 0;
    } else {
        meta.clef = skeleton.meta.clef;
        meta.key_fifths = skeleton.meta.key.has_value() ? skeleton.meta.key->fifths : 0;
    }
    return meta;
}

common::Result<void> build_canonical_tracks(const skeleton::SkeletonResult& skeleton,
                                            ScoreDocument& document,
                                            const TargetStaffMeta& target_meta) {
    using common::ErrorCode;
    std::vector<TrackInfo> infos;
    // 1) 从 T15 的 meta.systems[].rows 收集轨道/staff 初始元数据（按首次出现自上而下）。
    for (const skeleton::SystemLayout& system : skeleton.meta.systems) {
        for (const skeleton::SystemRow& row : system.rows) {
            if (row.kind != skeleton::RowKind::kStaff || row.track.empty()) {
                continue;
            }
            if (row.staff < 0) {
                return common::make_error(ErrorCode::kWriteFailed,
                                          "track '" + row.track + "' 有负 staff 下标");
            }
            TrackInfo* info = find_track(infos, row.track);
            if (info == nullptr) {
                TrackInfo created;
                created.id = row.track;
                created.instrument = row.instrument;
                const auto transpose = resolved_transpose(row);
                if (!transpose.has_value()) {
                    return common::make_error(
                        ErrorCode::kWriteFailed,
                        "track '" + row.track + "': instrument '" +
                            std::string(common::instrument_name(row.instrument)) +
                            "' 需要显式 transpose_semitones");
                }
                created.transpose_semitones = *transpose;
                infos.push_back(std::move(created));
                info = &infos.back();
            }
            const std::size_t staff_index = static_cast<std::size_t>(row.staff);
            while (info->staves.size() <= staff_index) {
                Staff staff;
                staff.index = static_cast<int>(info->staves.size());
                if (row.staff == staff.index) {
                    staff.clef = row.clef;
                    if (row.key_explicit) {
                        staff.key = KeySignature{row.key_fifths, true};
                    }
                }
                info->staves.push_back(std::move(staff));
            }
        }
    }
    if (infos.empty()) {
        // 合成旧 assemble 测试/无 meta.systems：只有 target-only 轨道。
        TrackInfo target_info;
        target_info.id = target_meta.track;
        target_info.instrument = common::Instrument::kBass;
        target_info.transpose_semitones = target_meta.transpose_semitones;
        while (static_cast<int>(target_info.staves.size()) <= target_meta.staff) {
            Staff staff;
            staff.index = static_cast<int>(target_info.staves.size());
            staff.clef = target_meta.clef;
            target_info.staves.push_back(std::move(staff));
        }
        infos.push_back(std::move(target_info));
    }
    TrackInfo* target_info = find_track(infos, target_meta.track);
    if (target_info == nullptr) {
        TrackInfo created;
        created.id = target_meta.track;
        created.instrument = common::Instrument::kBass;
        created.transpose_semitones = target_meta.transpose_semitones;
        while (static_cast<int>(created.staves.size()) <= target_meta.staff) {
            Staff staff;
            staff.index = static_cast<int>(created.staves.size());
            staff.clef = target_meta.clef;
            created.staves.push_back(std::move(staff));
        }
        infos.push_back(std::move(created));
        target_info = &infos.back();
    }
    while (static_cast<int>(target_info->staves.size()) <= target_meta.staff) {
        Staff staff;
        staff.index = static_cast<int>(target_info->staves.size());
        staff.clef = target_meta.clef;
        target_info->staves.push_back(std::move(staff));
    }
    if (target_info->instrument == common::Instrument::kUnknown) {
        target_info->instrument = common::Instrument::kBass;
    }
    target_info->transpose_semitones = target_meta.transpose_semitones;

    // 2) target 投影 Note 补 canonical 字段（TAB 声音事实为主；written = sounding - transpose；
    //    拼写按该小节写谱调号）。旧 writer 继续只读 string/fret，字节不变。
    const bool target_tab_capable = common::instrument_has_tab(target_info->instrument);
    for (Measure& measure : document.measures) {
        for (Beat& beat : measure.beats) {
            for (Note& note : beat.notes) {
                note.staff = target_meta.staff;
                if (target_tab_capable && note.string >= 1 &&
                    note.string <= static_cast<int>(document.header.tuning.size())) {
                    note.tab = common::TabPosition{note.string, note.fret};
                    const int sounding =
                        document.header.tuning[static_cast<std::size_t>(note.string - 1)] +
                        note.fret;
                    const int written = sounding - target_meta.transpose_semitones;
                    note.written_pitch = common::pitch_from_midi(written, measure.key_fifths);
                } else {
                    note.tab.reset();
                    // 非 TAB 目标（staff-only）：保留 staff-only 路径已给出的 written_pitch；
                    // 仅当它是没有 written_pitch 的 TAB 残留时才清空并保持无效。
                    if (target_tab_capable) {
                        note.written_pitch.reset();
                    }
                }
            }
        }
    }

    // 3) 目标 staff 的写谱 clef/key 初始+变化：多行路径用 T23 逐格 effective（含 unknown/
    //    由未知到已知的变化）；legacy 仍从投影 measures 推导（旧目标路径不变）。
    Staff& target_staff = target_info->staves[static_cast<std::size_t>(target_meta.staff)];
    target_staff.index = target_meta.staff;
    target_staff.clef_changes.clear();
    target_staff.key_changes.clear();
    if (!target_meta.legacy_curves && !target_meta.effective.empty()) {
        bool initialized = false;
        TargetStaffCell previous;
        for (std::size_t index = 0; index < document.measures.size(); ++index) {
            const int display = document.measures[index].source_index > 0
                                    ? document.measures[index].source_index
                                    : static_cast<int>(index) + 1;
            const auto effective = target_meta.effective.find(display);
            if (effective == target_meta.effective.end()) {
                continue;
            }
            if (!initialized) {
                target_staff.clef = effective->second.clef;
                target_staff.key = effective->second.key;
                previous = effective->second;
                initialized = true;
                continue;
            }
            if (effective->second.clef != previous.clef) {
                target_staff.clef_changes.push_back(
                    skeleton::ClefChange{display, effective->second.clef});
            }
            const bool same_key =
                effective->second.key.has_value() == previous.key.has_value() &&
                (!effective->second.key.has_value() || *effective->second.key == *previous.key);
            if (!same_key) {
                target_staff.key_changes.push_back(KeyChange{
                    display,
                    effective->second.key.has_value()
                        ? std::optional<int>{effective->second.key->fifths}
                        : std::nullopt,
                    effective->second.key.has_value() ? effective->second.key->major : true});
            }
            previous = effective->second;
        }
        if (!initialized) {
            target_staff.clef = target_meta.clef;
            target_staff.key.reset();
        }
    } else if (document.measures.empty()) {
        target_staff.clef = target_meta.clef;
        target_staff.key.reset();
    } else {
        target_staff.clef = document.measures.front().clef;
        KeySignature previous_key{document.measures.front().key_fifths,
                                  document.measures.front().key_major};
        target_staff.key = previous_key;
        skeleton::Clef previous_clef = target_staff.clef;
        for (std::size_t index = 1; index < document.measures.size(); ++index) {
            const Measure& measure = document.measures[index];
            const int display =
                measure.source_index > 0 ? measure.source_index : static_cast<int>(index) + 1;
            const KeySignature key{measure.key_fifths, measure.key_major};
            if (!(previous_key == key)) {
                target_staff.key_changes.push_back(KeyChange{display, key.fifths, key.major});
                previous_key = key;
            }
            if (measure.clef != previous_clef) {
                target_staff.clef_changes.push_back(skeleton::ClefChange{display, measure.clef});
                previous_clef = measure.clef;
            }
        }
    }

    // 4) 每显示格的在场轨集合：T15 的 meta.systems[].rows（无则 crop.rows；都无则 target-only）。
    std::map<int, std::set<common::TrackId>> present_by_display;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        std::set<common::TrackId> present;
        const skeleton::SystemLayout* system = find_system(skeleton.meta, crop.system);
        if (system != nullptr && !system->rows.empty()) {
            for (const skeleton::SystemRow& row : system->rows) {
                if (row.kind == skeleton::RowKind::kStaff && !row.track.empty()) {
                    present.insert(row.track);
                }
            }
        } else if (!crop.rows.empty()) {
            for (const skeleton::MeasureRow& row : crop.rows) {
                if (row.kind == skeleton::RowKind::kStaff && !row.track.empty()) {
                    present.insert(row.track);
                }
            }
        }
        if (present.empty()) {
            present.insert(target_meta.track);
        } else if (present.count(target_meta.track) == 0) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "target track '" + target_meta.track + "' 在 measure " +
                                          std::to_string(crop.index) + " 缺席");
        }
        present_by_display[crop.index] = std::move(present);
    }

    // 5) 逐轨逐物理小节构建 Track/TrackMeasure；目标轨内容 = 投影 target staff；非目标轨
    //    present 但空 beats（T17 填），缺席 presented=false + 空 staves（不伪装休止）。
    std::vector<Track> tracks;
    tracks.reserve(infos.size());
    for (const TrackInfo& info : infos) {
        Track track;
        TrackHeader& header = track.header;
        header.id = info.id;
        if (info.id == target_meta.track) {
            const common::Instrument target_instrument =
                info.instrument != common::Instrument::kUnknown ? info.instrument
                                                                : common::Instrument::kBass;
            const bool tab_capable = common::instrument_has_tab(target_instrument);
            header.name = target_instrument == common::Instrument::kBass ? "Bass" : info.id;
            header.instrument = target_instrument;
            header.transpose_semitones = info.transpose_semitones;
            header.string_count = tab_capable ? document.header.string_count : 0;
            header.tuning = tab_capable ? document.header.tuning : std::vector<int>{};
            header.fret_count = document.header.fret_count;
            header.clef_transpose = tab_capable ? document.header.clef_transpose : 0;
            header.program = common::default_program(target_instrument);
        } else {
            header.name = info.id;
            header.instrument = info.instrument;
            header.transpose_semitones = info.transpose_semitones;
            header.string_count = 0;
            header.tuning.clear();
            header.fret_count = 24;
            header.clef_transpose = 0;
            header.program.reset();
        }
        track.staves = info.staves;
        track.measures.resize(document.measures.size());
        tracks.push_back(std::move(track));
    }
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const Measure& projected = document.measures[index];
        const int display =
            projected.source_index > 0 ? projected.source_index : static_cast<int>(index) + 1;
        const auto present_it = present_by_display.find(display);
        std::set<common::TrackId> present;
        if (present_it != present_by_display.end()) {
            present = present_it->second;
        } else {
            present.insert(target_meta.track);
        }
        for (std::size_t track_index = 0; track_index < tracks.size(); ++track_index) {
            const TrackInfo& info = infos[track_index];
            const bool is_target = info.id == target_meta.track;
            TrackMeasure measure;
            measure.measure_index = static_cast<int>(index) + 1;
            measure.present = is_target || present.count(info.id) != 0;
            if (measure.present) {
                measure.staves.resize(info.staves.size());
                for (std::size_t staff_index = 0; staff_index < info.staves.size(); ++staff_index) {
                    StaffMeasure content;
                    content.clef = info.staves[staff_index].clef;
                    content.key = info.staves[staff_index].key;
                    if (is_target && static_cast<int>(staff_index) == target_meta.staff) {
                        content.clef = projected.clef;
                        content.key = KeySignature{projected.key_fifths, projected.key_major};
                        if (!target_meta.legacy_curves) {
                            const auto effective = target_meta.effective.find(display);
                            if (effective != target_meta.effective.end()) {
                                content.clef = effective->second.clef;
                                content.key = effective->second.key;
                            }
                        }
                        content.beats = projected.beats;
                        content.slurs = projected.slurs;
                    }
                    measure.staves[staff_index] = std::move(content);
                }
            }
            tracks[track_index].measures[index] = std::move(measure);
        }
    }
    document.tracks = std::move(tracks);
    document.target = TargetRef{target_meta.track, target_meta.staff};
    return {};
}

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
