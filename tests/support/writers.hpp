#pragma once

// 跨层测试：assemble 装配与 writers 写出所需的最小 skeleton/measure 文档构造器。
#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/assemble/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::test_support {

inline skeleton::SkeletonResult make_skeleton(int string_count = 4) {
    skeleton::SkeletonResult result;
    result.meta.string_count = string_count;
    result.meta.clef = skeleton::Clef::kBass;
    result.meta.time_signatures.push_back(skeleton::TimeSignature{1, 4, 4});
    return result;
}

inline skeleton::MeasureCrop make_crop(int index, int multi_rest_count = 1) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.multi_rest_count = multi_rest_count;
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    return crop;
}

inline measure::MeasureResult make_measures(std::vector<int> indices) {
    measure::MeasureResult result;
    result.cells.reserve(indices.size());
    for (const int index : indices) {
        // 测试只关心 TAB 读数：休止/审计留空，序列化按旧键重组时不会凭空多出条目。
        measure::MeasureCell cell;
        measure::MeasureData data;
        data.index = index;
        data.time_beats = 4;
        data.time_beat_type = 4;
        cell.measure = std::move(data);
        result.cells.push_back(std::move(cell));
    }
    return result;
}

inline assemble::WriterMetadata make_metadata(std::string title, std::string artist = "",
                                              int string_count = 4) {
    assemble::WriterMetadata value;
    value.title = std::move(title);
    value.artist = std::move(artist);
    if (string_count != 4) {
        value.tuning = {23, 28, 33, 38, 43};
    }
    return value;
}

// lossy/warning 断言小工具：LayoutResult 与 WriteResult 各自有同名容器字段。
inline bool has_lossy_code(const std::vector<assemble::LossyReason>& reasons,
                           std::string_view code) {
    return std::any_of(reasons.begin(), reasons.end(),
                       [code](const assemble::LossyReason& reason) { return reason.code == code; });
}

inline bool has_lossy_code(const assemble::LayoutResult& layout, std::string_view code) {
    return has_lossy_code(layout.lossy_reasons, code);
}

inline bool has_lossy_code(const writers::WriteResult& result, std::string_view code) {
    return has_lossy_code(result.lossy_reasons, code);
}

inline bool has_warning(const assemble::LayoutResult& layout, std::string_view needle) {
    return std::any_of(
        layout.warnings.begin(), layout.warnings.end(),
        [needle](const std::string& warning) { return warning.find(needle) != std::string::npos; });
}

inline bool same_lossy_reasons(const std::vector<assemble::LossyReason>& left,
                               const std::vector<assemble::LossyReason>& right) {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (left[index].code != right[index].code || left[index].message != right[index].message) {
            return false;
        }
    }
    return true;
}

// canonical 目标文档的 header/measures 投影：从 target 轨的 target staff 同步，validate 校验
// 两者一致。
inline void sync_target_projection(assemble::ScoreDocument& document) {
    if (!document.target.has_value()) {
        return;
    }
    const assemble::Track* track = nullptr;
    for (const assemble::Track& candidate : document.tracks) {
        if (candidate.header.id == document.target->track) {
            track = &candidate;
            break;
        }
    }
    if (track == nullptr || document.target->staff < 0 ||
        document.target->staff >= static_cast<int>(track->staves.size())) {
        return;
    }
    document.header.string_count = track->header.string_count;
    document.header.tuning = track->header.tuning;
    document.header.fret_count = track->header.fret_count;
    document.header.clef_transpose = track->header.clef_transpose;
    for (std::size_t index = 0; index < document.measures.size(); ++index) {
        const assemble::StaffMeasure& content =
            track->measures[index].staves[static_cast<std::size_t>(document.target->staff)];
        assemble::Measure& projected = document.measures[index];
        projected.clef = content.clef;
        if (content.key.has_value()) {
            projected.key_fifths = content.key->fifths;
            projected.key_major = content.key->major;
        } else {
            projected.key_fifths = 0;
            projected.key_major = true;
        }
        projected.beats = content.beats;
        projected.slurs = content.slurs;
    }
}

// 4 个四分音符填满 4/4 的 canonical 目标 bass 文档：tracks/target 非空，header/measures 投影
// 与 target 轨一致，严格写出不应有 warning/lossy。
inline assemble::ScoreDocument complete_document(std::string title = "stub") {
    assemble::ScoreDocument document;
    document.header.title = std::move(title);
    document.header.tempo = 120;

    assemble::Measure measure;
    measure.index = 1;
    measure.source_index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    measure.clef = skeleton::Clef::kBass;
    measure.key_major = true;
    document.measures.push_back(std::move(measure));

    assemble::Track track;
    track.header.id = "bass";
    track.header.name = "Bass";
    track.header.instrument = common::Instrument::kBass;
    track.header.transpose_semitones = -12;
    track.header.string_count = 4;
    track.header.tuning = {28, 33, 38, 43};
    track.header.fret_count = 24;
    track.header.clef_transpose = -12;
    track.header.program = 33;
    assemble::Staff staff;
    staff.index = 0;
    staff.clef = skeleton::Clef::kBass;
    staff.key = assemble::KeySignature{0, true};
    track.staves.push_back(std::move(staff));

    assemble::TrackMeasure track_measure;
    track_measure.measure_index = 1;
    track_measure.present = true;
    assemble::StaffMeasure content;
    content.clef = skeleton::Clef::kBass;
    content.key = assemble::KeySignature{0, true};
    for (int beat = 0; beat < 4; ++beat) {
        assemble::Note note;
        note.string = 1;
        note.fret = beat;
        note.kind = assemble::NoteKind::kNormal;
        note.staff = 0;
        note.tab = common::TabPosition{1, beat};
        note.written_pitch = common::pitch_from_midi(40 + beat, 0);
        assemble::Beat quarter;
        quarter.duration = assemble::DurationValue::kQuarter;
        quarter.notes.push_back(std::move(note));
        content.beats.push_back(std::move(quarter));
    }
    track_measure.staves.push_back(std::move(content));
    track.measures.push_back(std::move(track_measure));
    document.tracks.push_back(std::move(track));
    document.target = assemble::TargetRef{"bass", 0};
    sync_target_projection(document);
    return document;
}

}  // namespace aiaomr::test_support
