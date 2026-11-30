#pragma once

// 跨层测试：writers 装配所需的最小 skeleton/measure 文档构造器。
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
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

inline writers::WriterMetadata make_metadata(std::string title, std::string artist = "",
                                             int string_count = 4) {
    writers::WriterMetadata value;
    value.title = std::move(title);
    value.artist = std::move(artist);
    if (string_count != 4) {
        value.tuning = {23, 28, 33, 38, 43};
    }
    return value;
}

}  // namespace aiaomr::test_support
