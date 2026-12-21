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

// 4 个四分音符填满 4/4：严格写出不应有 warning/lossy 的完整文档。
inline assemble::ScoreDocument complete_document(std::string title = "stub") {
    assemble::ScoreDocument document;
    document.header.title = std::move(title);
    document.header.string_count = 4;
    document.header.tuning = {28, 33, 38, 43};
    document.header.tempo = 120;
    assemble::Measure measure;
    measure.index = 1;
    measure.time_beats = 4;
    measure.time_beat_type = 4;
    for (int beat = 0; beat < 4; ++beat) {
        assemble::Beat note;
        note.duration = assemble::DurationValue::kQuarter;
        note.notes.push_back(
            assemble::Note{1, static_cast<int>(beat), assemble::NoteKind::kNormal, false, {}});
        measure.beats.push_back(std::move(note));
    }
    document.measures.push_back(std::move(measure));
    return document;
}

}  // namespace aiaomr::test_support
