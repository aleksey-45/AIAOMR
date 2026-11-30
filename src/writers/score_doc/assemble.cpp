#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <cstdio>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"

#include "rhythm.hpp"

namespace aiaomr::writers {
namespace {

using common::ErrorCode;

// 标准贝斯调弦（MIDI，低音弦在前）；GP5 只有 7 个调弦槽位。
std::optional<std::vector<int>> standard_bass_tuning(int string_count) {
    switch (string_count) {
    case 4:
        return std::vector<int>{28, 33, 38, 43}; // E1 A1 D2 G2
    case 5:
        return std::vector<int>{23, 28, 33, 38, 43}; // B0 E1 A1 D2 G2
    case 6:
        return std::vector<int>{23, 28, 33, 38, 43, 48}; // + C3
    case 7:
        return std::vector<int>{23, 28, 33, 38, 43, 48, 53}; // + F3
    default:
        return std::nullopt;
    }
}

// 有损降级：既进人读 warning，也进结构化 lossy_reasons（code 供下游分类）。
void add_lossy(LayoutResult& result, std::string code, std::string message) {
    result.warnings.push_back(message);
    result.lossy_reasons.push_back(LossyReason{std::move(code), std::move(message)});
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

} // namespace

Result<LayoutResult> assemble_layout(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const WriterMetadata& metadata,
                                     const std::vector<measure::StaffSymbols>& staff_symbols) {
    LayoutResult result;
    const skeleton::ScoreMeta& meta = skeleton.meta;
    ScoreHeader& header = result.document.header;

    header.title = metadata.title;
    header.artist = metadata.artist;
    header.tabber = metadata.tabber;
    header.string_count = meta.string_count;
    if (header.string_count < 4 || header.string_count > 7) {
        if (true) { std::fprintf(stderr, "DEBUG assemble error at %d\n", __LINE__); } return common::make_error(ErrorCode::kWriteFailed,
                                  "skeleton string_count=" + std::to_string(header.string_count) +
                                      " 不在 4..7（GP5 调弦只有 7 个槽位）");
    }
    if (metadata.tuning.empty()) {
        const auto tuning = standard_bass_tuning(header.string_count);
        if (!tuning.has_value()) {
            if (true) { std::fprintf(stderr, "DEBUG assemble error at %d\n", __LINE__); } return common::make_error(ErrorCode::kWriteFailed, "没有标准调弦可用");
        }
        header.tuning = *tuning;
        result.warnings.push_back("调弦未提供，使用标准贝斯调弦（" +
                                  std::to_string(header.string_count) + " 弦）");
    } else {
        header.tuning = metadata.tuning;
        if (header.tuning.size() != static_cast<std::size_t>(header.string_count)) {
            if (true) { std::fprintf(stderr, "DEBUG assemble error at %d\n", __LINE__); } return common::make_error(ErrorCode::kWriteFailed, "tuning 长度与 string_count 不一致");
        }
    }
    header.fret_count = metadata.fret_count;
    header.clef_transpose = metadata.clef_transpose;
    if (metadata.tempo > 0) {
        header.tempo = metadata.tempo;
    } else {
        // skeleton 不读 BPM（outline §1.4），缺省不是错误但必须让人看见。
        header.tempo = 120;
        result.warnings.push_back("tempo 未提供，按 120 写出");
    }

    // 显示格顺序是装配的最小结构契约：错序会让反复/拍号/结尾全部错位。
    if (skeleton.measures.empty()) {
        if (true) { std::fprintf(stderr, "DEBUG assemble error at %d\n", __LINE__); } return common::make_error(ErrorCode::kWriteFailed, "skeleton 没有可装配的小节");
    }
    int previous_display = 0;
    std::set<int> display_indices;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        if (crop.index <= 0) {
            if (true) { std::fprintf(stderr, "DEBUG assemble error at %d\n", __LINE__); } return common::make_error(ErrorCode::kWriteFailed,
                                      "skeleton 显示格 index<=0，无法装配");
        }
        if (crop.index <= previous_display) {
            if (true) { std::fprintf(stderr, "DEBUG assemble error at %d\n", __LINE__); } return common::make_error(ErrorCode::kWriteFailed,
                                      "skeleton 显示格 index 非严格递增（" +
                                          std::to_string(previous_display) + " -> " +
                                          std::to_string(crop.index) + "），小节顺序不可信");
        }
        previous_display = crop.index;
        display_indices.insert(crop.index);
    }

    std::map<int, const measure::MeasureData*> data_by_index;
    // 单一 cells 容器：只挑有 TAB 子结果的格子；重复 index 的判定口径与旧 measures 向量一致。
    for (const measure::MeasureCell& cell : measures.cells) {
        if (!cell.measure.has_value()) {
            continue;
        }
        const measure::MeasureData& data = *cell.measure;
        if (data_by_index.count(data.index) != 0) {
            add_lossy(result, "measure_data_duplicate",
                      "measure " + std::to_string(data.index) +
                          ": MeasureData 重复，后续忽略（该格读数取第一份）");
            continue;
        }
        data_by_index[data.index] = &data;
    }

    // 真实节奏：时值/休止来自 staff 符号，音高/是否有音来自 TAB（见 rhythm.cpp）。
    detail::RhythmBuild rhythm = detail::build_rhythm(skeleton, measures, staff_symbols);
    for (const std::string& warning : rhythm.warnings) {
        result.warnings.push_back(warning);
    }
    for (LossyReason& reason : rhythm.lossy_reasons) {
        result.lossy_reasons.push_back(std::move(reason));
    }
    result.alignment = std::move(rhythm.alignment);

    // 反复：barline 的 side 表示边界归属；start=格左缘，end=格右缘。
    // kRepeatBoth 在一个边界上同时关闭前一段、开启后一段。
    std::map<int, bool> repeat_open;
    std::map<int, int> repeat_close;
    std::map<int, BarlineStyle> barline_style;
    int final_bar_downgraded = 0;
    int repeat_close_defaulted = 0;
    const auto close_at = [&](int display) {
        if (display < 1) {
            add_lossy(result, "repeat_close_unmatched", "反复结束在小节左缘但前面没有小节，未写出");
            return;
        }
        repeat_close[display] = repeat_times(meta, display);
    };
    const auto place_barline = [&](const skeleton::BarlineMark& bar, BarlineStyle style) {
        // 双/终小节线画在 boundary 的右侧；side=start 表示它属于前一格右缘。
        const int target = bar.side == skeleton::BarlineSide::kEnd ? bar.measure : bar.measure - 1;
        if (target < 1) {
            add_lossy(result, "barline_unmatched", "小节线在首格左缘，前面没有小节可写");
            return;
        }
        barline_style[target] = style;
        if (style == BarlineStyle::kFinal) {
            ++final_bar_downgraded;
        }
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
            place_barline(bar, BarlineStyle::kDouble);
            break;
        case skeleton::BarlineKind::kFinal:
            place_barline(bar, BarlineStyle::kFinal);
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
    if (final_bar_downgraded > 0) {
        // GP5 header 只有 double 位（0x80），没有独立 final 类型；按 double 写出并明确告知。
        result.warnings.push_back("GP5 无独立 final 小节线，按 double 写出（" +
                                  std::to_string(final_bar_downgraded) + " 处）");
    }

    // 结尾反复（volta）：pass 从 1 起，映射到 repeatAlternative 的位掩码。
    std::map<int, int> alternative;
    for (const skeleton::EndingMark& ending : meta.endings) {
        if (ending.pass < 1 || ending.pass > 8) {
            add_lossy(result, "ending_pass_invalid",
                      "ending pass=" + std::to_string(ending.pass) + " 不可读，未写出");
            continue;
        }
        if (ending.from_measure <= 0 || ending.to_measure < ending.from_measure) {
            add_lossy(result, "ending_range_invalid", "ending 范围非法，未写出");
            continue;
        }
        for (int display = ending.from_measure; display <= ending.to_measure; ++display) {
            alternative[display] |= 1 << (ending.pass - 1);
        }
    }

    if (!meta.navigations.empty()) {
        add_lossy(result, "navigation_dropped",
                  "导航记号未写出（" + std::to_string(meta.navigations.size()) + " 处）");
    }

    int missing_time_measures = 0;
    int first_missing_time = 0;
    std::size_t total_measures = 0;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        total_measures +=
            static_cast<std::size_t>(crop.multi_rest_count < 1 ? 1 : crop.multi_rest_count);
    }
    result.document.measures.reserve(total_measures);
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        int count = crop.multi_rest_count;
        if (count < 1) {
            add_lossy(result, "multi_rest_count_invalid",
                      "measure " + std::to_string(crop.index) +
                          ": multi_rest_count=" + std::to_string(count) + "，按 1 处理");
            count = 1;
        }
        const auto data_it = data_by_index.find(crop.index);
        const measure::MeasureData* data =
            data_it == data_by_index.end() ? nullptr : data_it->second;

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
            if (missing_time_measures == 0) {
                first_missing_time = crop.index;
            }
            ++missing_time_measures;
        }

        skeleton::KeySignature key = effective_key(meta, crop.index);
        if (key.fifths < -7 || key.fifths > 7) {
            result.warnings.push_back("measure " + std::to_string(crop.index) + ": 调号 fifths=" +
                                      std::to_string(key.fifths) + " 超出 -7..7");
        }

        if (count > 1 && data != nullptr && !data->columns.empty()) {
            add_lossy(result, "multi_rest_tab_notes_dropped",
                      "measure " + std::to_string(crop.index) +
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
                const auto open_it = repeat_open.find(crop.index);
                if (open_it != repeat_open.end()) {
                    measure.repeat_open = open_it->second;
                }
            }
            if (offset == count - 1) {
                const auto close_it = repeat_close.find(crop.index);
                if (close_it != repeat_close.end()) {
                    if (close_it->second >= 2) {
                        measure.repeat_close = close_it->second;
                    } else {
                        // 反复结束已检出，但 xN 次数数字读不出：按最常见的 x2 写出并 warning，
                        // 不因一个数字丢掉整个反复结构（用户可后续在 GP 里改次数）。
                        measure.repeat_close = 2;
                        ++repeat_close_defaulted;
                    }
                }
            }
            const auto alt_it = alternative.find(crop.index);
            if (alt_it != alternative.end()) {
                measure.repeat_alternative = alt_it->second;
            }
            if (offset == count - 1) {
                const auto style_it = barline_style.find(crop.index);
                if (style_it != barline_style.end()) {
                    measure.barline = style_it->second;
                }
            }
            const auto rhythm_it = rhythm.beats_by_display.find(crop.index);
            if (rhythm_it != rhythm.beats_by_display.end()) {
                measure.beats = rhythm_it->second;
            }
            result.document.measures.push_back(std::move(measure));
        }
    }

    if (repeat_close_defaulted > 0) {
        result.warnings.push_back("反复结束次数不可读，按 x2 写出（" +
                                  std::to_string(repeat_close_defaulted) + " 处）");
    }

    // 反复开始写到最后一格右缘（或任何不在显示格里的位置）时没有小节承接：
    // 必须显式报损失，不能像 std::map 查不到那样静默丢。
    for (const auto& [display, open] : repeat_open) {
        if (!open || display_indices.count(display) != 0) {
            continue;
        }
        add_lossy(result, "repeat_open_lost",
                  "反复开始写到显示格 " + std::to_string(display) +
                      "，该格不存在（末格右缘/越界），未写出");
    }
    for (const auto& [display, data] : data_by_index) {
        if (data->index != 0 && display_indices.count(display) == 0) {
            add_lossy(result, "measure_data_unmatched",
                      "measure " + std::to_string(display) +
                          ": MeasureData 没有对应的显示格，未写出");
        }
    }

    if (missing_time_measures > 0) {
        add_lossy(result, "time_signature_defaulted",
                  "缺少拍号，按 4/4 写出（" + std::to_string(missing_time_measures) +
                      " 个小节，从 measure " + std::to_string(first_missing_time) + " 起）");
    }

    if (result.document.measures.empty()) {
        if (true) { std::fprintf(stderr, "DEBUG assemble error at %d\n", __LINE__); } return common::make_error(ErrorCode::kWriteFailed, "skeleton 没有可装配的小节");
    }
    return result;
}

} // namespace aiaomr::writers
