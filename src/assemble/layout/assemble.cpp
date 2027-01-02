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
#include "aiaomr/assemble/api.hpp"

#include "rhythm.hpp"
#include "rhythm_internal.hpp"
#include "score_meta.hpp"
#include "tracks/model.hpp"
#include "tracks/validate.hpp"

namespace aiaomr::assemble {
namespace {

using common::ErrorCode;

// 缺省目标乐器：来自 skeleton 目标行；旧单行/缺失时沿用 bass 领域默认。
common::Instrument target_instrument(const skeleton::ScoreMeta& meta) {
    for (const skeleton::SystemLayout& system : meta.systems) {
        for (const skeleton::SystemRow& row : system.rows) {
            if (row.kind == skeleton::RowKind::kStaff && row.target &&
                row.instrument != common::Instrument::kUnknown) {
                return row.instrument;
            }
        }
    }
    return common::Instrument::kBass;
}

// 有损降级：既进人读 warning，也进结构化 lossy_reasons（code 供下游分类）。
void add_lossy(LayoutResult& result, std::string code, std::string message) {
    result.warnings.push_back(message);
    result.lossy_reasons.push_back(LossyReason{std::move(code), std::move(message)});
}

int repeat_times(const skeleton::ScoreMeta& meta, int display_index) {
    for (const skeleton::RepeatMark& mark : meta.repeat_counts) {
        if (mark.measure == display_index) {
            return mark.times;
        }
    }
    return 0;
}

// 装配头部：弦数/调弦/速度缺省与校验；所有 warning 顺序与旧实现一致。
Result<void> fill_header(ScoreHeader& header, const skeleton::ScoreMeta& meta,
                         const WriterMetadata& metadata, LayoutResult& result) {
    header.title = metadata.title;
    header.artist = metadata.artist;
    header.tabber = metadata.tabber;
    const common::Instrument target = target_instrument(meta);
    const bool tab_capable = common::instrument_has_tab(target);
    header.string_count = meta.string_count;
    if (header.string_count == 0 && !metadata.tuning.empty()) {
        // staff-only 谱没有 TAB 线可数弦：按调用方给定的调弦长度确定弦数。
        header.string_count = static_cast<int>(metadata.tuning.size());
        result.warnings.push_back("skeleton 未读到 TAB 弦数，按 tuning 长度取 " +
                                  std::to_string(header.string_count));
    }
    if (!tab_capable) {
        if (!metadata.tuning.empty()) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      std::string("非 TAB 乐器 ") +
                                          std::string(common::instrument_name(target)) +
                                          " 不使用调弦；显式 tuning 不适用于该轨");
        }
        header.string_count = 0;
        header.tuning.clear();
    } else if (header.string_count == 0) {
        // fretted 乐器即使没有 TAB 行也需要缺省弦数；0=未知，不当作已知检测值。
        header.string_count = common::default_string_count(target);
        if (header.string_count > 0) {
            result.warnings.push_back("skeleton 未读到 TAB 弦数，按 " +
                                      std::string(common::instrument_name(target)) + " 缺省弦数 " +
                                      std::to_string(header.string_count) + " 取");
        }
    }
    if (tab_capable && (header.string_count < 4 || header.string_count > 7)) {
        return common::make_error(ErrorCode::kWriteFailed,
                                  "skeleton string_count=" + std::to_string(header.string_count) +
                                      " 不在 4..7（TAB 调弦只有 7 个槽位）");
    }
    if (tab_capable && metadata.tuning.empty()) {
        const auto tuning = common::default_tuning(target, header.string_count);
        if (!tuning.has_value()) {
            return common::make_error(
                ErrorCode::kWriteFailed,
                std::string("没有 ") + std::string(common::instrument_name(target)) +
                    " 的标准调弦可用（string_count=" + std::to_string(header.string_count) + "）");
        }
        header.tuning = *tuning;
        result.warnings.push_back(
            target == common::Instrument::kBass
                ? "调弦未提供，使用标准贝斯调弦（" + std::to_string(header.string_count) + " 弦）"
                : "调弦未提供，使用 " + std::string(common::instrument_name(target)) +
                      " 标准调弦（" + std::to_string(header.string_count) + " 弦）");
    } else if (tab_capable) {
        header.tuning = metadata.tuning;
        if (header.tuning.size() != static_cast<std::size_t>(header.string_count)) {
            return common::make_error(ErrorCode::kWriteFailed, "tuning 长度与 string_count 不一致");
        }
    }
    header.fret_count = metadata.fret_count;
    header.clef_transpose = tab_capable ? metadata.clef_transpose : 0;
    if (metadata.tempo > 0) {
        header.tempo = metadata.tempo;
    } else {
        // skeleton 不读 BPM（outline §1.4），缺省不是错误但必须让人看见。
        header.tempo = 120;
        result.warnings.push_back("tempo 未提供，按 120 写出");
    }
    return {};
}

// 显示格顺序是装配的最小结构契约：错序会让反复/拍号/结尾全部错位。
Result<std::set<int>> validate_display_order(const std::vector<skeleton::MeasureCrop>& crops) {
    if (crops.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, "skeleton 没有可装配的小节");
    }
    int previous_display = 0;
    std::set<int> display_indices;
    for (const skeleton::MeasureCrop& crop : crops) {
        if (crop.index <= 0) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "skeleton 显示格 index<=0，无法装配");
        }
        if (crop.index <= previous_display) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "skeleton 显示格 index 非严格递增（" +
                                          std::to_string(previous_display) + " -> " +
                                          std::to_string(crop.index) + "），小节顺序不可信");
        }
        previous_display = crop.index;
        display_indices.insert(crop.index);
    }
    return display_indices;
}

// 把 skeleton 的系统边界转成显示小节号断行；system 不可用/顺序异常时不猜，保持空。
std::vector<int> derive_system_breaks(const skeleton::SkeletonResult& skeleton) {
    if (skeleton.meta.systems.empty() || skeleton.measures.empty()) {
        return {};
    }
    std::set<int> known_systems;
    for (const skeleton::SystemLayout& system : skeleton.meta.systems) {
        known_systems.insert(system.index);
    }
    std::vector<int> breaks;
    int previous_system = 0;
    int previous_display = 0;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        if (crop.index <= 0 || crop.system <= 0 || known_systems.count(crop.system) == 0 ||
            crop.system < previous_system) {
            return {};
        }
        if (previous_system != 0 && crop.system != previous_system) {
            breaks.push_back(previous_display);
        }
        previous_system = crop.system;
        previous_display = crop.index;
    }
    return breaks;
}

std::map<int, const measure::MeasureCell*> index_cells(const measure::MeasureResult& measures,
                                                       LayoutResult& result) {
    std::map<int, const measure::MeasureCell*> cells_by_index;
    // 单一 cells 容器：重复 index 的整格取第一份（measure/rests/beats 同一来源），
    // 后续带 MeasureData 的重复格记 lossy；装配与 rhythm 共用这张表。
    for (const measure::MeasureCell& cell : measures.cells) {
        const int index = cell.index();
        if (index <= 0) {
            continue;
        }
        if (cells_by_index.count(index) != 0) {
            if (cell.measure.has_value()) {
                add_lossy(result, "measure_data_duplicate",
                          "measure " + std::to_string(index) +
                              ": MeasureData 重复，后续忽略（该格读数取第一份）");
            }
            continue;
        }
        cells_by_index[index] = &cell;
    }
    return cells_by_index;
}

std::map<int, const measure::MeasureData*>
measure_data_by_index(const std::map<int, const measure::MeasureCell*>& cells_by_index) {
    std::map<int, const measure::MeasureData*> data_by_index;
    for (const auto& [index, cell] : cells_by_index) {
        if (cell->measure.has_value()) {
            data_by_index[index] = &*cell->measure;
        }
    }
    return data_by_index;
}

struct BarlinePlan {
    std::map<int, bool> repeat_open;
    std::map<int, int> repeat_close;
    std::map<int, BarlineStyle> barline_style;
    int final_downgraded{0};
};

// 反复：barline 的 side 表示边界归属；start=格左缘，end=格右缘。
// kRepeatBoth 在一个边界上同时关闭前一段、开启后一段。
BarlinePlan collect_barline_plan(const skeleton::ScoreMeta& meta, LayoutResult& result) {
    BarlinePlan plan;
    const auto close_at = [&](int display) {
        if (display < 1) {
            add_lossy(result, "repeat_close_unmatched", "反复结束在小节左缘但前面没有小节，未写出");
            return;
        }
        plan.repeat_close[display] = repeat_times(meta, display);
    };
    const auto place_barline = [&](const skeleton::BarlineMark& bar, BarlineStyle style) {
        // 双/终小节线画在 boundary 的右侧；side=start 表示它属于前一格右缘。
        const int target = bar.side == skeleton::BarlineSide::kEnd ? bar.measure : bar.measure - 1;
        if (target < 1) {
            add_lossy(result, "barline_unmatched", "小节线在首格左缘，前面没有小节可写");
            return;
        }
        plan.barline_style[target] = style;
        if (style == BarlineStyle::kFinal) {
            ++plan.final_downgraded;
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
                plan.repeat_open[bar.measure] = true;
            } else {
                plan.repeat_open[bar.measure + 1] = true;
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
                plan.repeat_open[bar.measure] = true;
            } else {
                close_at(bar.measure);
                plan.repeat_open[bar.measure + 1] = true;
            }
            break;
        }
    }
    if (plan.final_downgraded > 0) {
        // 目标格式的小节线只有 double 位，没有独立 final 类型；按 double 写出并明确告知。
        result.warnings.push_back("目标格式无独立 final 小节线，按 double 写出（" +
                                  std::to_string(plan.final_downgraded) + " 处）");
    }
    return plan;
}

// 结尾反复（volta）：pass 从 1 起，映射到 repeatAlternative 的位掩码。
std::map<int, int> collect_repeat_alternatives(const skeleton::ScoreMeta& meta,
                                               LayoutResult& result) {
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
    return alternative;
}

std::size_t count_total_measures(const std::vector<skeleton::MeasureCrop>& crops) {
    std::size_t total = 0;
    for (const skeleton::MeasureCrop& crop : crops) {
        total += static_cast<std::size_t>(crop.multi_rest_count < 1 ? 1 : crop.multi_rest_count);
    }
    return total;
}

struct MeasureLoopState {
    int missing_time_measures{0};
    int first_missing_time{0};
    int repeat_close_defaulted{0};
};

struct MeasureCropInfo {
    int count{1};
    int beats{4};
    int beat_type{4};
    skeleton::KeySignature key;
    skeleton::Clef clef{skeleton::Clef::kUnknown};
};

// 读取一个显示格的展开参数；warning/lossy 的 push 顺序与旧实现一致。
MeasureCropInfo prepare_crop(const skeleton::MeasureCrop& crop, const measure::MeasureData* data,
                             const skeleton::ScoreMeta& meta, LayoutResult& result,
                             MeasureLoopState& state, const detail::TargetStaffMeta& target_meta) {
    MeasureCropInfo info;
    info.count = crop.multi_rest_count;
    if (info.count < 1) {
        add_lossy(result, "multi_rest_count_invalid",
                  "measure " + std::to_string(crop.index) + ": multi_rest_count=" +
                      std::to_string(crop.multi_rest_count) + "，按 1 处理");
        info.count = 1;
    }
    // 与 rhythm 共用有效拍号单源：MeasureData.time 优先 → skeleton meta 传播 → 4/4 默认。
    const detail::EffectiveTimeSignature time =
        detail::effective_time_signature(meta, data, crop.index);
    info.beats = time.beats;
    info.beat_type = time.beat_type;
    if (time.defaulted) {
        if (state.missing_time_measures == 0) {
            state.first_missing_time = crop.index;
        }
        ++state.missing_time_measures;
    }
    if (target_meta.legacy_curves) {
        info.key = detail::effective_key(meta, crop.index);
        info.clef = detail::effective_clef(meta, crop.index);
    } else {
        // 多行路径：T23 逐格生效 clef/key（目标行 effective）；不读全局 meta.clef/key。
        // 旧投影 measure.key_fifths 为 int；目标 key unknown 时写占位 0，canonical key 为空。
        const auto effective = target_meta.effective.find(crop.index);
        if (effective != target_meta.effective.end()) {
            info.clef = effective->second.clef;
            info.key = effective->second.key.has_value()
                           ? skeleton::KeySignature{crop.index, effective->second.key->fifths,
                                                    effective->second.key->major}
                           : skeleton::KeySignature{crop.index, 0, true};
        } else {
            info.key = skeleton::KeySignature{crop.index, target_meta.key_fifths, true};
            info.clef = target_meta.clef;
        }
    }
    if (info.key.fifths < -7 || info.key.fifths > 7) {
        result.warnings.push_back("measure " + std::to_string(crop.index) + ": 调号 fifths=" +
                                  std::to_string(info.key.fifths) + " 超出 -7..7");
    }
    if (info.count > 1 && data != nullptr && !data->columns.empty()) {
        add_lossy(result, "multi_rest_tab_notes_dropped",
                  "measure " + std::to_string(crop.index) +
                      ": 多小节休止格里有 TAB 音符，展开后 beats 仍为空");
    }
    return info;
}

// 逐显示格展开小节（含多小节休止占位、反复/结尾/小节线落位与 beats 挂接）。
void append_measures(const skeleton::SkeletonResult& skeleton,
                     const std::map<int, const measure::MeasureData*>& data_by_index,
                     const detail::RhythmBuild& rhythm, const BarlinePlan& plan,
                     const std::map<int, int>& alternative, LayoutResult& result,
                     MeasureLoopState& state, const detail::TargetStaffMeta& target_meta) {
    const skeleton::ScoreMeta& meta = skeleton.meta;
    result.document.measures.reserve(count_total_measures(skeleton.measures));
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto data_it = data_by_index.find(crop.index);
        const measure::MeasureData* data =
            data_it == data_by_index.end() ? nullptr : data_it->second;
        const MeasureCropInfo info = prepare_crop(crop, data, meta, result, state, target_meta);

        const auto open_it = plan.repeat_open.find(crop.index);
        const auto close_it = plan.repeat_close.find(crop.index);
        int repeat_close = -1;
        if (close_it != plan.repeat_close.end()) {
            if (close_it->second >= 2) {
                repeat_close = close_it->second;
            } else {
                // 反复结束已检出，但 xN 次数数字读不出：按最常见的 x2 写出并 warning，
                // 不因一个数字丢掉整个反复结构（用户可后续在 GP 里改次数）。
                repeat_close = 2;
                ++state.repeat_close_defaulted;
            }
        }
        const auto alt_it = alternative.find(crop.index);
        const auto style_it = plan.barline_style.find(crop.index);
        const auto rhythm_it = rhythm.beats_by_display.find(crop.index);
        const auto slurs_it = rhythm.slurs_by_display.find(crop.index);

        for (int offset = 0; offset < info.count; ++offset) {
            Measure measure;
            measure.index = static_cast<int>(result.document.measures.size()) + 1;
            measure.source_index = crop.index;
            measure.time_beats = info.beats;
            measure.time_beat_type = info.beat_type;
            measure.key_fifths = info.key.fifths;
            measure.key_major = info.key.major;
            measure.clef = info.clef;
            if (offset == 0 && open_it != plan.repeat_open.end()) {
                measure.repeat_open = open_it->second;
            }
            if (offset == info.count - 1) {
                if (close_it != plan.repeat_close.end()) {
                    measure.repeat_close = repeat_close;
                }
                if (style_it != plan.barline_style.end()) {
                    measure.barline = style_it->second;
                }
            }
            if (alt_it != alternative.end()) {
                measure.repeat_alternative = alt_it->second;
            }
            if (rhythm_it != rhythm.beats_by_display.end()) {
                measure.beats = rhythm_it->second;
            }
            if (slurs_it != rhythm.slurs_by_display.end()) {
                measure.slurs = slurs_it->second;
            }
            result.document.measures.push_back(std::move(measure));
        }
    }
}

// 收尾 lossy：顺序与旧实现一致（反复默认 → 反复开始丢失 → 多余 MeasureData → 拍号默认）。
void report_assembly_losses(const BarlinePlan& plan, const std::map<int, int>& alternative,
                            const std::set<int>& display_indices,
                            const std::map<int, const measure::MeasureData*>& data_by_index,
                            const MeasureLoopState& state, LayoutResult& result) {
    if (state.repeat_close_defaulted > 0) {
        // 读不出 xN 次数时按 x2 写出是“猜了一个音乐结构值”，不能只给 warning：
        // 必须进 lossy，strict 写层据此拒绝；默认写出时也让人/下游看到。
        add_lossy(result, "repeat_count_defaulted",
                  "反复结束次数不可读，按 x2 写出（" +
                      std::to_string(state.repeat_close_defaulted) + " 处）");
    }

    // 反复开始写到最后一格右缘（或任何不在显示格里的位置）时没有小节承接：
    // 必须显式报损失，不能像 std::map 查不到那样静默丢。
    for (const auto& [display, open] : plan.repeat_open) {
        if (!open || display_indices.count(display) != 0) {
            continue;
        }
        add_lossy(result, "repeat_open_lost",
                  "反复开始写到显示格 " + std::to_string(display) +
                      "，该格不存在（末格右缘/越界），未写出");
    }
    // 反复结束 / 双终小节线 / ending 落到不存在的显示格时同样不能静默丢（append_measures 只按
    // crop.index 查表，越界项永远查不到）。
    for (const auto& [display, times] : plan.repeat_close) {
        if (display_indices.count(display) != 0) {
            continue;
        }
        add_lossy(result, "repeat_close_unmatched",
                  "反复结束写到显示格 " + std::to_string(display) + "，该格不存在（越界），未写出");
    }
    for (const auto& [display, style] : plan.barline_style) {
        if (display_indices.count(display) != 0) {
            continue;
        }
        add_lossy(result, "barline_unmatched",
                  "小节线样式写到显示格 " + std::to_string(display) +
                      "，该格不存在（越界），未写出");
    }
    for (const auto& [display, mask] : alternative) {
        if (display_indices.count(display) != 0) {
            continue;
        }
        add_lossy(result, "ending_range_invalid",
                  "ending 覆盖显示格 " + std::to_string(display) + "，该格不存在（越界），未写出");
    }
    for (const auto& [display, data] : data_by_index) {
        if (data->index != 0 && display_indices.count(display) == 0) {
            add_lossy(result, "measure_data_unmatched",
                      "measure " + std::to_string(display) +
                          ": MeasureData 没有对应的显示格，未写出");
        }
    }

    if (state.missing_time_measures > 0) {
        add_lossy(result, "time_signature_defaulted",
                  "缺少拍号，按 4/4 写出（" + std::to_string(state.missing_time_measures) +
                      " 个小节，从 measure " + std::to_string(state.first_missing_time) + " 起）");
    }
}

} // namespace

Result<LayoutResult> assemble_layout(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const WriterMetadata& metadata,
                                     const std::vector<measure::StaffSymbols>& staff_symbols,
                                     const std::vector<measure::StaffRowSymbols>& staff_rows) {
    LayoutResult result;
    const skeleton::ScoreMeta& meta = skeleton.meta;
    ScoreHeader& header = result.document.header;
    const detail::TargetStaffMeta target_meta = detail::resolve_target_meta(skeleton);

    const Result<void> header_result = fill_header(header, meta, metadata, result);
    if (!header_result.ok()) {
        return header_result.error();
    }
    // 导航记号保留在模型中（显示格 index 语义）；GP7 writer 记 navigation_dropped，MusicXML 写出。
    result.document.navigations = meta.navigations;

    const Result<std::set<int>> order = validate_display_order(skeleton.measures);
    if (!order.ok()) {
        return order.error();
    }
    const std::set<int>& display_indices = order.value();
    result.document.system_break_after = derive_system_breaks(skeleton);

    const std::map<int, const measure::MeasureCell*> cells_by_index = index_cells(measures, result);
    const std::map<int, const measure::MeasureData*> data_by_index =
        measure_data_by_index(cells_by_index);

    // 真实节奏：时值/休止优先来自 staff 符号；音高优先 TAB，TAB 缺列时用 staff 音高。
    detail::RhythmBuild rhythm =
        detail::build_rhythm(skeleton, cells_by_index, staff_symbols, header, target_meta);
    for (const std::string& warning : rhythm.warnings) {
        result.warnings.push_back(warning);
    }
    for (LossyReason& reason : rhythm.lossy_reasons) {
        result.lossy_reasons.push_back(std::move(reason));
    }
    result.alignment = std::move(rhythm.alignment);

    const BarlinePlan plan = collect_barline_plan(meta, result);
    const std::map<int, int> alternative = collect_repeat_alternatives(meta, result);

    MeasureLoopState state;
    append_measures(skeleton, data_by_index, rhythm, plan, alternative, result, state, target_meta);
    report_assembly_losses(plan, alternative, display_indices, data_by_index, state, result);

    // canonical track 容器（T18B）：目标投影已完整；补 Note 写谱音高/TAB 并按 T15 行元数据
    // 构建全部 Track/Staff/TrackMeasure；非目标轨内容由 T17 填（present 占位为空 beats）。
    if (auto built = detail::build_canonical_tracks(skeleton, result.document, target_meta);
        !built) {
        return built.error();
    }
    if (!staff_rows.empty()) {
        if (auto rows =
                detail::apply_staff_rows(skeleton, staff_rows, data_by_index, result.document);
            !rows) {
            return rows.error();
        }
    }

    return result;
}

ScoreValidation validate_score(const ScoreDocument& document) {
    return detail::validate_track_document(document, {});
}

ScoreValidation validate_score(const ScoreDocument& document,
                               std::span<const common::TrackId> write_tracks) {
    return detail::validate_track_document(document, write_tracks);
}

std::vector<std::string> validate_system_breaks(const ScoreDocument& document) {
    std::vector<std::string> errors;
    detail::validate_system_breaks(document, errors);
    return errors;
}

} // namespace aiaomr::assemble
