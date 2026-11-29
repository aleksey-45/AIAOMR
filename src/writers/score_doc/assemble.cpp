#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::writers {
namespace {

using common::ErrorCode;

// 标准贝斯调弦（MIDI，低音弦在前）；GP5 只有 7 个调弦槽位。
std::optional<std::vector<int>> standard_bass_tuning(int string_count) {
    switch (string_count) {
        case 4: return std::vector<int>{28, 33, 38, 43};              // E1 A1 D2 G2
        case 5: return std::vector<int>{23, 28, 33, 38, 43};          // B0 E1 A1 D2 G2
        case 6: return std::vector<int>{23, 28, 33, 38, 43, 48};      // + C3
        case 7: return std::vector<int>{23, 28, 33, 38, 43, 48, 53};  // + F3
        default: return std::nullopt;
    }
}

skeleton::KeySignature effective_key(const skeleton::ScoreMeta& meta, int display_index) {
    skeleton::KeySignature key;
    key.measure = 1;
    key.fifths = 0;
    key.major = true;
    if (meta.key.has_value()) {
        key = *meta.key;
    }
    for (const skeleton::KeySignature& change : meta.key_changes) {
        if (change.measure > display_index) {
            break;
        }
        key = change;
    }
    return key;
}

int repeat_times(const skeleton::ScoreMeta& meta, int display_index) {
    for (const skeleton::RepeatMark& mark : meta.repeat_counts) {
        if (mark.measure == display_index) {
            return mark.times;
        }
    }
    return 0;
}

void collect_time_signature(const skeleton::ScoreMeta& meta, int display_index, int& beats,
                            int& beat_type) {
    beats = 0;
    beat_type = 0;
    for (const skeleton::TimeSignature& signature : meta.time_signatures) {
        if (signature.measure > display_index) {
            break;
        }
        beats = signature.beats;
        beat_type = signature.beat_type;
    }
}

}  // namespace

Result<LayoutResult> assemble_layout(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const WriterMetadata& metadata) {
    LayoutResult result;
    const skeleton::ScoreMeta& meta = skeleton.meta;
    ScoreHeader& header = result.document.header;

    header.title = metadata.title;
    header.artist = metadata.artist;
    header.tabber = metadata.tabber;
    header.string_count = meta.string_count;
    if (header.string_count < 4 || header.string_count > 7) {
        return common::make_error(ErrorCode::kWriteFailed,
                                  "skeleton string_count=" +
                                      std::to_string(header.string_count) +
                                      " 不在 4..7（GP5 调弦只有 7 个槽位）");
    }
    if (metadata.tuning.empty()) {
        const auto tuning = standard_bass_tuning(header.string_count);
        if (!tuning.has_value()) {
            return common::make_error(ErrorCode::kWriteFailed, "没有标准调弦可用");
        }
        header.tuning = *tuning;
        result.warnings.push_back("调弦未提供，使用标准贝斯调弦（" +
                                  std::to_string(header.string_count) + " 弦）");
    } else {
        header.tuning = metadata.tuning;
        if (header.tuning.size() != static_cast<std::size_t>(header.string_count)) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "tuning 长度与 string_count 不一致");
        }
    }
    header.fret_count = metadata.fret_count;
    header.clef_transpose = metadata.clef_transpose;
    header.tempo = metadata.tempo;

    std::map<int, const measure::MeasureData*> data_by_index;
    for (const measure::MeasureData& data : measures.measures) {
        if (data_by_index.count(data.index) != 0) {
            result.warnings.push_back("measure " + std::to_string(data.index) +
                                      ": MeasureData 重复，后续忽略");
            continue;
        }
        data_by_index[data.index] = &data;
    }

    // 反复：barline 的 side 表示边界归属；start=格左缘，end=格右缘。
    // kRepeatBoth 在一个边界上同时关闭前一段、开启后一段。
    std::map<int, bool> repeat_open;
    std::map<int, int> repeat_close;
    int double_or_final_bar = 0;
    const auto close_at = [&](int display) {
        if (display < 1) {
            result.warnings.push_back("反复结束在小节左缘但前面没有小节，未写出");
            return;
        }
        repeat_close[display] = repeat_times(meta, display);
    };
    for (const skeleton::BarlineMark& bar : meta.barlines) {
        if (bar.measure < 1) {
            result.warnings.push_back("小节线 measure<=0，跳过");
            continue;
        }
        switch (bar.kind) {
            case skeleton::BarlineKind::kSingle:
                break;
            case skeleton::BarlineKind::kDouble:
            case skeleton::BarlineKind::kFinal:
                ++double_or_final_bar;
                break;
            case skeleton::BarlineKind::kRepeatStart:
                if (bar.side == skeleton::BarlineSide::kStart) {
                    repeat_open[bar.measure] = true;
                } else {
                    repeat_open[bar.measure + 1] = true;
                }
                break;
            case skeleton::BarlineKind::kRepeatEnd:
                if (bar.side == skeleton::BarlineSide::kEnd) {
                    close_at(bar.measure);
                } else {
                    close_at(bar.measure - 1);
                }
                break;
            case skeleton::BarlineKind::kRepeatBoth:
                if (bar.side == skeleton::BarlineSide::kStart) {
                    close_at(bar.measure - 1);
                    repeat_open[bar.measure] = true;
                } else {
                    close_at(bar.measure);
                    repeat_open[bar.measure + 1] = true;
                }
                break;
        }
    }
    if (double_or_final_bar > 0) {
        result.warnings.push_back("double/final 小节线未写出（" +
                                  std::to_string(double_or_final_bar) + " 处）");
    }

    // 结尾反复（volta）：pass 从 1 起，映射到 repeatAlternative 的位掩码。
    std::map<int, int> alternative;
    for (const skeleton::EndingMark& ending : meta.endings) {
        if (ending.pass < 1 || ending.pass > 8) {
            result.warnings.push_back("ending pass=" + std::to_string(ending.pass) +
                                      " 不可读，未写出");
            continue;
        }
        if (ending.from_measure <= 0 || ending.to_measure < ending.from_measure) {
            result.warnings.push_back("ending 范围非法，未写出");
            continue;
        }
        for (int display = ending.from_measure; display <= ending.to_measure; ++display) {
            alternative[display] |= 1 << (ending.pass - 1);
        }
    }

    if (!meta.navigations.empty()) {
        result.warnings.push_back("导航记号未写出（" +
                                  std::to_string(meta.navigations.size()) + " 处）");
    }

    bool warned_missing_time = false;
    std::size_t total_measures = 0;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        total_measures += static_cast<std::size_t>(crop.multi_rest_count < 1
                                                       ? 1
                                                       : crop.multi_rest_count);
    }
    result.document.measures.reserve(total_measures);
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        if (crop.index <= 0) {
            result.warnings.push_back("显示格 index<=0，跳过");
            continue;
        }
        int count = crop.multi_rest_count;
        if (count < 1) {
            result.warnings.push_back("measure " + std::to_string(crop.index) +
                                      ": multi_rest_count=" + std::to_string(count) +
                                      "，按 1 处理");
            count = 1;
        }
        const auto data_it = data_by_index.find(crop.index);
        const measure::MeasureData* data = data_it == data_by_index.end() ? nullptr
                                                                          : data_it->second;

        int beats = 0;
        int beat_type = 0;
        if (data != nullptr && data->time_beats > 0 && data->time_beat_type > 0) {
            beats = data->time_beats;
            beat_type = data->time_beat_type;
        } else {
            collect_time_signature(meta, crop.index, beats, beat_type);
        }
        if (beats <= 0 || beat_type <= 0) {
            beats = 4;
            beat_type = 4;
            if (!warned_missing_time) {
                result.warnings.push_back("缺少拍号，按 4/4 写出（从 measure " +
                                          std::to_string(crop.index) + " 起）");
                warned_missing_time = true;
            }
        }

        skeleton::KeySignature key = effective_key(meta, crop.index);
        if (key.fifths < -7 || key.fifths > 7) {
            result.warnings.push_back("measure " + std::to_string(crop.index) +
                                      ": 调号 fifths=" + std::to_string(key.fifths) +
                                      " 超出 -7..7");
        }

        if (count > 1 && data != nullptr && !data->columns.empty()) {
            result.warnings.push_back("measure " + std::to_string(crop.index) +
                                      ": 多小节休止格里有 TAB 音符，展开后 beats 仍为空");
        }

        for (int offset = 0; offset < count; ++offset) {
            Measure measure;
            measure.index = static_cast<int>(result.document.measures.size()) + 1;
            measure.source_index = crop.index;
            measure.time_beats = beats;
            measure.time_beat_type = beat_type;
            measure.key_fifths = key.fifths;
            measure.key_major = key.major;
            if (offset == 0) {
                measure.repeat_open = repeat_open[crop.index];
            }
            if (offset == count - 1) {
                const auto close_it = repeat_close.find(crop.index);
                if (close_it != repeat_close.end()) {
                    if (close_it->second >= 2) {
                        measure.repeat_close = close_it->second;
                    } else {
                        result.warnings.push_back(
                            "measure " + std::to_string(crop.index) +
                            ": 反复次数不可读，未写出反复");
                    }
                }
            }
            const auto alt_it = alternative.find(crop.index);
            if (alt_it != alternative.end()) {
                measure.repeat_alternative = alt_it->second;
            }
            result.document.measures.push_back(std::move(measure));
        }
    }

    if (result.document.measures.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, "skeleton 没有可装配的小节");
    }
    return result;
}

}  // namespace aiaomr::writers
