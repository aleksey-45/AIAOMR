#include "rhythm_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/pitch.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/assemble/api.hpp"

namespace aiaomr::assemble::detail {
namespace {

// 缺拍号时的声明默认（time_signature_defaulted）；只有 effective_time_signature 返回
// defaulted 或拍号无法用整数 tick 表达时才用到，3840 由 measure_ticks(4, 4) 导出。
constexpr int kDefaultTimeBeats = 4;
constexpr int kDefaultTimeBeatType = 4;

std::optional<DurationValue> rest_kind_duration(measure::RestKind kind) {
    switch (kind) {
    case measure::RestKind::kWhole:
        return DurationValue::kWhole;
    case measure::RestKind::kHalf:
        return DurationValue::kHalf;
    case measure::RestKind::kQuarter:
        return DurationValue::kQuarter;
    case measure::RestKind::kEighth:
        return DurationValue::kEighth;
    case measure::RestKind::kSixteenth:
        return DurationValue::kSixteenth;
    case measure::RestKind::kThirtySecond:
        return DurationValue::kThirtySecond;
    case measure::RestKind::kSixtyFourth:
        return DurationValue::kSixtyFourth;
    case measure::RestKind::kUnknown:
        return std::nullopt;
    }
    return std::nullopt;
}

// 符干/符尾/梁层数 → 时值。实心无符干/空心无符干的证据不足时不返回（不猜）。
std::optional<DurationValue> head_duration(const measure::NoteHead& head,
                                           const measure::Stem* stem) {
    if (head.fill == measure::NoteHeadFill::kHollow) {
        return stem != nullptr ? DurationValue::kHalf : DurationValue::kWhole;
    }
    if (stem == nullptr) {
        return std::nullopt;
    }
    const int layers = std::max(stem->beam_layers, stem->flag_hooks);
    if (layers < 0) {
        return std::nullopt;
    }
    switch (layers) {
    case 0:
        return DurationValue::kQuarter;
    case 1:
        return DurationValue::kEighth;
    case 2:
        return DurationValue::kSixteenth;
    case 3:
        return DurationValue::kThirtySecond;
    default:
        return std::nullopt;
    }
}

void append_rest_events(const skeleton::MeasureCrop& crop, const measure::RestData* rests,
                        int bar_ticks, std::vector<RhythmEvent>& events) {
    if (rests == nullptr) {
        return;
    }
    for (const measure::StaffRest& rest : rests->rests) {
        const auto duration = rest_kind_duration(rest.kind);
        if (!duration.has_value()) {
            continue;
        }
        RhythmEvent event;
        event.rest = true;
        // rest.box 已在裁片坐标；x_ratio 只用于 TAB 列对齐，不参与休止定位。
        event.x = static_cast<double>(crop.box.x) + rest.box.x + rest.box.width / 2.0;
        if (rest.full_bar) {
            if (const auto whole = whole_bar_rest(bar_ticks); whole.has_value()) {
                event.duration = whole->duration;
                event.dotted = whole->dotted;
            } else {
                event.duration = *duration;
            }
        } else {
            event.duration = *duration;
            event.dotted = rest.dot_count == 1;
            if (rest.dot_count >= 2) {
                event.duration_known = false;
            }
        }
        events.push_back(std::move(event));
    }
}

// staff 事件上的连音记号标注（slur 区间 / pair slide 起点），在事件按 x 排序之后调用：
// 事件下标即时间顺序；head 下标经 event_of_head 映射到事件。

// 端点发声音高 → 连音语义：后音更高=hammer-on、后音更低=pull-off；相等/判不出=generic slur。
SlurKind slur_kind(const RhythmEvent& from_event, int from_head, const RhythmEvent& to_event,
                   int to_head) {
    const auto pitch_of_head = [](const RhythmEvent& event, int head) {
        for (std::size_t position = 0; position < event.heads.size(); ++position) {
            if (event.heads[position] == head && position < event.pitches.size()) {
                return event.pitches[position];
            }
        }
        return -1;
    };
    const int from_pitch = pitch_of_head(from_event, from_head);
    const int to_pitch = pitch_of_head(to_event, to_head);
    if (from_pitch < 0 || to_pitch < 0 || from_pitch == to_pitch) {
        return SlurKind::kSlur;
    }
    return to_pitch > from_pitch ? SlurKind::kHammerOn : SlurKind::kPullOff;
}

// slur 弧按 head 起止产出事件级 span（from_event..to_event 闭区间端点）；后续映射为
// 拍下标，由 writer 写出（GP7 为 Beat 级 Legato 链，起点/终点与中间拍均在链内）。
void annotate_slurs(const std::vector<measure::NoteHead>& noteheads,
                    const std::vector<measure::ConnectorMark>& connectors,
                    const std::vector<RhythmEvent>& events, std::vector<RhythmSlur>* slurs) {
    std::vector<int> event_of_head(noteheads.size(), -1);
    for (std::size_t event_index = 0; event_index < events.size(); ++event_index) {
        for (const int head : events[event_index].heads) {
            if (head >= 0 && static_cast<std::size_t>(head) < event_of_head.size()) {
                event_of_head[static_cast<std::size_t>(head)] = static_cast<int>(event_index);
            }
        }
    }
    for (const measure::ConnectorMark& connector : connectors) {
        if (connector.kind != "slur" || connector.from_head < 0 || connector.to_head < 0) {
            continue;
        }
        const std::size_t from = static_cast<std::size_t>(connector.from_head);
        const std::size_t to = static_cast<std::size_t>(connector.to_head);
        if (from >= event_of_head.size() || to >= event_of_head.size()) {
            continue;
        }
        const int from_event = event_of_head[from];
        const int to_event = event_of_head[to];
        if (from_event < 0 || to_event <= from_event) {
            continue;
        }
        if (slurs != nullptr) {
            const RhythmEvent& from_rhythm = events[static_cast<std::size_t>(from_event)];
            const RhythmEvent& to_rhythm = events[static_cast<std::size_t>(to_event)];
            slurs->push_back(RhythmSlur{
                from_event, to_event,
                slur_kind(from_rhythm, connector.from_head, to_rhythm, connector.to_head)});
        }
    }
}

// pair slide：按 head→event 映射把起点/目标挂到起点事件；目标缺失/倒序仍保留在起点事件上，
// 由 apply_pair_slides 统一记 slide_dropped（这样 unmapped 计数也只在这里出现一次）。
void annotate_pair_slides(const std::vector<measure::NoteHead>& noteheads,
                          const std::vector<measure::StaffSlidePair>& slide_pairs,
                          std::vector<RhythmEvent>& events, int* slide_unmapped) {
    std::vector<int> event_of_head(noteheads.size(), -1);
    for (std::size_t event_index = 0; event_index < events.size(); ++event_index) {
        for (const int head : events[event_index].heads) {
            if (head >= 0 && static_cast<std::size_t>(head) < event_of_head.size()) {
                event_of_head[static_cast<std::size_t>(head)] = static_cast<int>(event_index);
            }
        }
    }
    for (const measure::StaffSlidePair& pair : slide_pairs) {
        if (pair.from_head < 0 || pair.to_head < 0 || pair.from_head == pair.to_head) {
            continue;
        }
        const std::size_t from = static_cast<std::size_t>(pair.from_head);
        const std::size_t to = static_cast<std::size_t>(pair.to_head);
        if (from >= event_of_head.size() || to >= event_of_head.size()) {
            continue;
        }
        const int from_event = event_of_head[from];
        const int to_event = event_of_head[to];
        if (from_event < 0) {
            if (slide_unmapped != nullptr) {
                ++(*slide_unmapped);
            }
            continue;
        }
        RhythmSlide slide;
        slide.from_head = pair.from_head;
        slide.to_head = pair.to_head;
        slide.to_event = to_event > from_event ? to_event : -1;
        slide.legato = pair.kind == measure::StaffSlidePairKind::kLegatoSlide;
        events[static_cast<std::size_t>(from_event)].pair_slides.push_back(slide);
    }
}

} // namespace

EffectiveTimeSignature effective_time_signature(const skeleton::ScoreMeta& meta,
                                                const measure::MeasureData* data,
                                                int display_index) {
    EffectiveTimeSignature time;
    // 先清空再从 meta 传播，避免空 meta 直接沿用结构体默认而漏标 defaulted。
    time.beats = 0;
    time.beat_type = 0;
    if (data != nullptr && data->time_beats > 0 && data->time_beat_type > 0) {
        time.beats = data->time_beats;
        time.beat_type = data->time_beat_type;
        return time;
    }
    for (const skeleton::TimeSignature& signature : meta.time_signatures) {
        if (signature.measure > display_index) {
            break;
        }
        time.beats = signature.beats;
        time.beat_type = signature.beat_type;
    }
    if (time.beats <= 0 || time.beat_type <= 0) {
        time.beats = kDefaultTimeBeats;
        time.beat_type = kDefaultTimeBeatType;
        time.defaulted = true;
    }
    return time;
}

int bar_ticks_for_time(const EffectiveTimeSignature& time) {
    if (const int ticks = measure_ticks(time.beats, time.beat_type); ticks > 0) {
        return ticks;
    }
    return measure_ticks(kDefaultTimeBeats, kDefaultTimeBeatType);
}

std::vector<RhythmEvent> collect_events(const skeleton::MeasureCrop& crop,
                                        const measure::StaffSymbols& symbols,
                                        const measure::RestData* rests,
                                        const PitchContext& pitch_context, int bar_ticks,
                                        int* slide_unmapped, std::vector<RhythmSlur>* slurs) {
    std::vector<RhythmEvent> events;
    std::vector<uint8_t> consumed(symbols.noteheads.size(), false);
    for (std::size_t stem_index = 0; stem_index < symbols.stems.size(); ++stem_index) {
        const measure::Stem& stem = symbols.stems[stem_index];
        std::vector<int> heads;
        for (const int head_index : stem.notehead_indices) {
            if (head_index >= 0 &&
                static_cast<std::size_t>(head_index) < symbols.noteheads.size()) {
                heads.push_back(head_index);
            }
        }
        if (heads.empty()) {
            continue;
        }
        const measure::NoteHead& first = symbols.noteheads[static_cast<std::size_t>(heads.front())];
        const auto duration = head_duration(first, &stem);
        RhythmEvent event;
        event.stem_index = static_cast<int>(stem_index);
        event.stem_up = stem.up;
        event.heads = heads;
        event.x = skeleton::staff_page_x(crop, first.cx);
        event.pitches.reserve(heads.size());
        for (const int head_index : heads) {
            event.pitches.push_back(
                staff_head_pitch(head_index, symbols, pitch_context).value_or(-1));
        }
        if (!duration.has_value()) {
            event.duration_known = false;
        } else {
            event.duration = *duration;
        }
        int dots = 0;
        for (const int head_index : heads) {
            consumed[static_cast<std::size_t>(head_index)] = true;
            // 附点几何已在 measure 关联时单源判定（含相对符头尺寸闸），这里只消费结果。
            dots =
                std::max(dots, symbols.noteheads[static_cast<std::size_t>(head_index)].dot_count);
        }
        // 和弦局部 tie：记录弧落在 heads 里的哪个下标，后续按该头的音高对应到 TAB 弦。
        for (const measure::ConnectorMark& connector : symbols.connectors) {
            if (connector.kind != "tie") {
                continue;
            }
            for (std::size_t position = 0; position < heads.size(); ++position) {
                if (heads[position] == connector.to_head) {
                    event.tie_in_heads.push_back(static_cast<int>(position));
                    break;
                }
            }
        }
        std::sort(event.tie_in_heads.begin(), event.tie_in_heads.end());
        event.tie_in_heads.erase(std::unique(event.tie_in_heads.begin(), event.tie_in_heads.end()),
                                 event.tie_in_heads.end());
        event.tie_in = !event.tie_in_heads.empty();
        if (dots >= 2) {
            event.duration_known = false;
        } else {
            event.dotted = dots == 1;
        }
        events.push_back(std::move(event));
    }
    // 没有符干的符头：空心=全音符；实心=时值未知（符干漏检，不猜）。
    // 全音符和弦没有符干：同 x 的多个空心头要合成一个 ChordEvent（一个时值），而不是
    // 每个符头各产一个 whole beat（m75–77/79 实测会变成 2×3840）。
    for (std::size_t index = 0; index < symbols.noteheads.size(); ++index) {
        if (consumed[index]) {
            continue;
        }
        const measure::NoteHead& head = symbols.noteheads[index];
        std::vector<int> indices{static_cast<int>(index)};
        if (head.fill == measure::NoteHeadFill::kHollow) {
            const double chord_x_tol = std::max(1.0, 0.25 * crop.deg);
            for (std::size_t other = index + 1; other < symbols.noteheads.size(); ++other) {
                if (consumed[other]) {
                    continue;
                }
                const measure::NoteHead& candidate = symbols.noteheads[other];
                if (candidate.fill == measure::NoteHeadFill::kHollow &&
                    std::abs(candidate.cx - head.cx) <= chord_x_tol) {
                    consumed[other] = true;
                    indices.push_back(static_cast<int>(other));
                }
            }
        }
        consumed[index] = true;
        RhythmEvent event;
        int dots = 0;
        for (const int member : indices) {
            const measure::NoteHead& member_head =
                symbols.noteheads[static_cast<std::size_t>(member)];
            const int pos = static_cast<int>(event.heads.size());
            event.heads.push_back(member);
            event.pitches.push_back(staff_head_pitch(member, symbols, pitch_context).value_or(-1));
            dots = std::max(dots, member_head.dot_count);
            for (const measure::ConnectorMark& connector : symbols.connectors) {
                if (connector.kind == "tie" && connector.to_head == member) {
                    event.tie_in_heads.push_back(pos);
                    event.tie_in = true;
                    break;
                }
            }
        }
        event.x = skeleton::staff_page_x(crop, head.cx);
        if (head.fill == measure::NoteHeadFill::kHollow) {
            event.duration = DurationValue::kWhole;
        } else {
            event.duration_known = false;
        }
        if (dots >= 2) {
            event.duration_known = false;
        } else {
            event.dotted = dots == 1;
        }
        events.push_back(std::move(event));
    }
    append_rest_events(crop, rests, bar_ticks, events);
    std::sort(events.begin(), events.end(),
              [](const RhythmEvent& left, const RhythmEvent& right) { return left.x < right.x; });
    // 附点八分后接同梁第二音：印谱常把第二音写成十六分；第二层梁只在符干间很短一段，
    // beam_layers 可能只剩 1 层（m8/m10 实测）。两音同梁、第一音附点八分、第二音无附点
    // 八分时，按附点节奏读第二音为十六分。
    std::vector<int> event_of_stem(symbols.stems.size(), -1);
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (events[i].stem_index >= 0) {
            event_of_stem[static_cast<std::size_t>(events[i].stem_index)] = static_cast<int>(i);
        }
    }
    for (const measure::BeamMark& beam : symbols.beams) {
        std::vector<int> members;
        for (const int stem : beam.stems) {
            if (stem >= 0 && static_cast<std::size_t>(stem) < event_of_stem.size() &&
                event_of_stem[static_cast<std::size_t>(stem)] >= 0) {
                members.push_back(event_of_stem[static_cast<std::size_t>(stem)]);
            }
        }
        std::sort(members.begin(), members.end(), [&events](int left, int right) {
            return events[static_cast<std::size_t>(left)].x <
                   events[static_cast<std::size_t>(right)].x;
        });
        if (members.size() == 2) {
            RhythmEvent& first = events[static_cast<std::size_t>(members[0])];
            RhythmEvent& second = events[static_cast<std::size_t>(members[1])];
            if (first.dotted && first.duration == DurationValue::kEighth && !second.dotted &&
                second.duration == DurationValue::kEighth) {
                second.duration = DurationValue::kSixteenth;
            }
        }
    }
    // 最小声部：同一 x 存在不同符干时，才是并行声部（不是按 x 或时值差硬拆）。
    // 另一个实测形态：上声部是空心全音符（无符干）、下声部是同 x 的带干二分音符（m24）。
    // 本谱的并行声部用 stem 方向区分（up=0 / down=1）；无同时异干的普通单声道
    // 小节保持全部 voice=0，既有行为不变。无符干事件/休止暂归 voice 0。
    bool simultaneous_stems = false;
    const double voice_x_tol = std::max(1.0, 0.3 * crop.deg);
    for (std::size_t i = 0; i < events.size() && !simultaneous_stems; ++i) {
        for (std::size_t j = i + 1; j < events.size(); ++j) {
            if (std::abs(events[j].x - events[i].x) > voice_x_tol) {
                continue;
            }
            const bool two_stems = events[i].stem_index >= 0 && events[j].stem_index >= 0 &&
                                   events[i].stem_index != events[j].stem_index;
            const bool whole_over_stem =
                (events[i].stem_index < 0 && events[j].stem_index >= 0 &&
                 events[i].duration == DurationValue::kWhole && !events[i].heads.empty()) ||
                (events[j].stem_index < 0 && events[i].stem_index >= 0 &&
                 events[j].duration == DurationValue::kWhole && !events[j].heads.empty());
            if (two_stems || whole_over_stem) {
                simultaneous_stems = true;
                break;
            }
        }
    }
    if (simultaneous_stems) {
        for (RhythmEvent& event : events) {
            event.voice = event.stem_index >= 0 && !event.stem_up ? 1 : 0;
        }
        // tick 约束只做候选选择：原分配若已经 2 声部都满小节，就不动。否则试一版
        // “rest 跟 x 上前一个有符干的声部 + 给晚入声部补起始休止”；只有改后全部声部
        // 都恰好满小节才采用（m20）。不靠它硬造时值，也不破坏原本满的小节。
        const auto totals_of = [&events, bar_ticks](const std::vector<RhythmEvent>& candidates) {
            std::vector<int> totals(2, 0);
            for (const RhythmEvent& event : candidates) {
                if (event.voice >= 0 && event.voice < 2) {
                    totals[static_cast<std::size_t>(event.voice)] +=
                        duration_ticks(event.duration, event.dotted);
                }
            }
            (void)bar_ticks;
            return totals;
        };
        const auto all_full = [bar_ticks](const std::vector<int>& totals) {
            return std::all_of(totals.begin(), totals.end(),
                               [bar_ticks](int total) { return total == bar_ticks; });
        };
        if (!all_full(totals_of(events))) {
            std::vector<RhythmEvent> candidate = events;
            int previous_voice = -1;
            for (RhythmEvent& event : candidate) {
                if (event.rest) {
                    if (previous_voice >= 0) {
                        event.voice = previous_voice;
                    }
                } else {
                    previous_voice = event.voice;
                }
            }
            for (int voice = 0; voice < 2; ++voice) {
                int total = 0;
                int first_event = -1;
                for (std::size_t i = 0; i < candidate.size(); ++i) {
                    if (candidate[i].voice != voice) {
                        continue;
                    }
                    total += duration_ticks(candidate[i].duration, candidate[i].dotted);
                    if (first_event < 0) {
                        first_event = static_cast<int>(i);
                    }
                }
                if (first_event < 0 || total <= 0 || total >= bar_ticks) {
                    continue;
                }
                const int missing = bar_ticks - total;
                std::optional<DurationValue> rest_value;
                bool rest_dotted = false;
                for (const DurationValue value :
                     {DurationValue::kWhole, DurationValue::kHalf, DurationValue::kQuarter,
                      DurationValue::kEighth, DurationValue::kSixteenth,
                      DurationValue::kThirtySecond, DurationValue::kSixtyFourth}) {
                    if (duration_ticks(value, false) == missing) {
                        rest_value = value;
                        break;
                    }
                    if (duration_ticks(value, true) == missing) {
                        rest_value = value;
                        rest_dotted = true;
                        break;
                    }
                }
                if (!rest_value.has_value()) {
                    continue;
                }
                RhythmEvent leading_rest;
                leading_rest.rest = true;
                leading_rest.voice = voice;
                leading_rest.duration = rest_value.value();
                leading_rest.dotted = rest_dotted;
                leading_rest.x = candidate[static_cast<std::size_t>(first_event)].x - 1.0;
                candidate.push_back(leading_rest);
            }
            if (all_full(totals_of(candidate))) {
                events = std::move(candidate);
                std::sort(events.begin(), events.end(),
                          [](const RhythmEvent& left, const RhythmEvent& right) {
                              return left.x < right.x;
                          });
            }
        }
    }
    annotate_slurs(symbols.noteheads, symbols.connectors, events, slurs);
    annotate_pair_slides(symbols.noteheads, symbols.slide_pairs, events, slide_unmapped);
    return events;
}

std::optional<Beat> whole_bar_rest(int bar_ticks) {
    for (const auto value : {DurationValue::kWhole, DurationValue::kHalf, DurationValue::kQuarter,
                             DurationValue::kEighth, DurationValue::kSixteenth,
                             DurationValue::kThirtySecond, DurationValue::kSixtyFourth}) {
        if (duration_ticks(value, false) == bar_ticks) {
            Beat beat;
            beat.duration = value;
            beat.kind = BeatKind::kRest;
            return beat;
        }
        if (duration_ticks(value, true) == bar_ticks) {
            Beat beat;
            beat.duration = value;
            beat.dotted = true;
            beat.kind = BeatKind::kRest;
            return beat;
        }
    }
    return std::nullopt;
}

std::optional<int> predecessor_fret(const std::vector<assemble::Note>& previous_notes, int string) {
    for (const assemble::Note& prior : previous_notes) {
        if (prior.string != string) {
            continue;
        }
        if (prior.kind == NoteKind::kDead) {
            return std::nullopt;
        }
        return prior.fret;
    }
    return std::nullopt;
}

int sounding_pitch(const std::vector<int>& tuning, int string, int fret) {
    if (string < 1 || static_cast<std::size_t>(string) > tuning.size()) {
        return -1;
    }
    return tuning[static_cast<std::size_t>(string - 1)] + fret;
}

std::vector<uint8_t> tab_tie_targets(const RhythmEvent& event,
                                     const std::vector<TabNoteSlot>& slots,
                                     const std::vector<assemble::Note>& previous_notes) {
    std::vector<uint8_t> targets(slots.size(), 0);
    for (std::size_t index = 0; index < slots.size(); ++index) {
        if (slots[index].note->tied) {
            targets[index] = 1;
        }
    }
    bool unresolved = false;
    if (event.tie_in_heads.empty()) {
        unresolved = event.tie_in; // 构造出的旧式事件只有事件级 tie_in
    } else {
        for (const int head : event.tie_in_heads) {
            if (head < 0 || static_cast<std::size_t>(head) >= event.pitches.size()) {
                unresolved = true;
                continue;
            }
            const int pitch = event.pitches[static_cast<std::size_t>(head)];
            std::vector<std::size_t> candidates;
            if (pitch >= 0) {
                for (std::size_t index = 0; index < slots.size(); ++index) {
                    if (slots[index].pitch == pitch) {
                        candidates.push_back(index);
                    }
                }
            }
            if (candidates.size() == 1) {
                targets[candidates.front()] = 1;
                continue;
            }
            std::vector<std::size_t> matching;
            for (const std::size_t index : candidates) {
                const measure::TabNote& note = *slots[index].note;
                const auto previous = predecessor_fret(previous_notes, note.string);
                if (previous.has_value() && *previous == note.fret) {
                    matching.push_back(index);
                }
            }
            if (matching.size() == 1) {
                targets[matching.front()] = 1;
            } else if (matching.size() > 1) {
                for (const std::size_t index : matching) {
                    targets[index] = 1;
                }
            } else {
                unresolved = true;
            }
        }
    }
    if (!unresolved) {
        return targets;
    }
    if (slots.size() == 1) {
        targets[0] = 1; // 单音事件：弧指的就是它，沿用旧语义
        return targets;
    }
    for (std::size_t index = 0; index < slots.size(); ++index) {
        targets[index] = 1;
    }
    return targets;
}

int match_tie_predecessor(int pitch, const std::vector<assemble::Note>& previous_notes,
                          const std::vector<uint8_t>& used, const std::vector<int>& tuning) {
    if (pitch >= 0) {
        for (std::size_t prior = 0; prior < previous_notes.size(); ++prior) {
            if (used[prior] != 0 || previous_notes[prior].kind == NoteKind::kDead) {
                continue;
            }
            const assemble::Note& note = previous_notes[prior];
            if (sounding_pitch(tuning, note.string, note.fret) == pitch) {
                return static_cast<int>(prior);
            }
        }
    }
    int only = -1;
    int available = 0;
    for (std::size_t prior = 0; prior < previous_notes.size(); ++prior) {
        if (used[prior] != 0 || previous_notes[prior].kind == NoteKind::kDead) {
            continue;
        }
        only = static_cast<int>(prior);
        ++available;
    }
    return available == 1 ? only : -1;
}

void fill_staff_pitch_beat(const RhythmEvent& event, const PitchContext& pitch_context,
                           const std::vector<assemble::Note>& previous_notes, Beat& beat,
                           int& staff_pitch_notes, int& tie_dropped) {
    // staff-only 轨（无 TAB 调弦）：event.pitches 已经是写谱
    // MIDI（PitchContext.clef_transpose=0）， 直接写 written_pitch，不定位弦品；tie
    // 按写谱音高匹配前驱。
    const bool staff_only = pitch_context.tuning.empty();
    // 无 TAB 列：tie 延续沿用上一事件音符；其余符头按谱面音高换算弦品。
    // 同拍多个音高必须落在不同弦上（同一拍同一弦不允许重复音），整组一起分配弦/品。
    std::vector<uint8_t> tied_positions(event.heads.size(), 0);
    if (event.tie_in && event.tie_in_heads.empty()) {
        std::fill(tied_positions.begin(), tied_positions.end(), static_cast<uint8_t>(1));
    } else {
        for (const int head : event.tie_in_heads) {
            if (head >= 0 && static_cast<std::size_t>(head) < tied_positions.size()) {
                tied_positions[static_cast<std::size_t>(head)] = 1;
            }
        }
    }
    std::vector<uint8_t> used_previous(previous_notes.size(), 0);
    std::vector<std::optional<assemble::Note>> ordered(event.heads.size());
    std::vector<std::pair<std::size_t, int>> pending; // (head 下标, 发声音高)
    std::vector<int> blocked_strings;                 // tie 延续已占用的弦
    int staff_pitch = 0;
    int dropped_ties = 0;
    bool complete = true;
    for (std::size_t head = 0; head < event.heads.size(); ++head) {
        const int pitch = head < event.pitches.size() ? event.pitches[head] : -1;
        if (tied_positions[head] != 0) {
            int prior = -1;
            if (staff_only) {
                int matches = 0;
                for (std::size_t candidate = 0; candidate < previous_notes.size(); ++candidate) {
                    const assemble::Note& note = previous_notes[candidate];
                    if (used_previous[candidate] != 0 || note.kind == NoteKind::kDead ||
                        !note.written_pitch.has_value() || note.written_pitch->midi != pitch) {
                        continue;
                    }
                    prior = static_cast<int>(candidate);
                    ++matches;
                }
                if (matches != 1) {
                    prior = -1;
                }
            } else {
                prior = match_tie_predecessor(pitch, previous_notes, used_previous,
                                              pitch_context.tuning);
            }
            if (prior >= 0) {
                assemble::Note note = previous_notes[static_cast<std::size_t>(prior)];
                note.kind = NoteKind::kTie;
                note.slides.clear();
                used_previous[static_cast<std::size_t>(prior)] = 1;
                if (!staff_only) {
                    blocked_strings.push_back(note.string);
                }
                ordered[head] = std::move(note);
                continue;
            }
            // 没有可靠前驱（休止/空拍/dead 之后或和弦对不上）：tie 丢失，按普通音补写。
            ++dropped_ties;
        }
        if (pitch < 0) {
            complete = false;
            continue;
        }
        if (staff_only) {
            const auto written = common::pitch_from_midi(pitch, pitch_context.key_fifths);
            if (!written.has_value()) {
                complete = false;
                continue;
            }
            assemble::Note note;
            note.kind = NoteKind::kNormal;
            note.written_pitch = *written;
            ordered[head] = std::move(note);
            ++staff_pitch;
            continue;
        }
        pending.emplace_back(head, pitch);
    }
    if (complete && !pending.empty()) {
        std::vector<int> pitches;
        pitches.reserve(pending.size());
        for (const auto& [head, pitch] : pending) {
            pitches.push_back(pitch);
        }
        const auto assigned = locate_chord_frets(pitches, pitch_context.tuning,
                                                 pitch_context.fret_count, blocked_strings);
        if (!assigned.has_value()) {
            complete = false;
        } else {
            for (std::size_t index = 0; index < pending.size(); ++index) {
                assemble::Note note;
                note.string = (*assigned)[index].first;
                note.fret = (*assigned)[index].second;
                note.kind = NoteKind::kNormal;
                ordered[pending[index].first] = std::move(note);
            }
            staff_pitch += static_cast<int>(pending.size());
        }
    }
    if (complete) {
        for (std::optional<assemble::Note>& note : ordered) {
            beat.notes.push_back(std::move(*note));
        }
        staff_pitch_notes += staff_pitch;
        tie_dropped += dropped_ties;
    } else {
        // 任一符头判不出音高/无可行弦分配：整拍保留 empty，不写半截和弦；该拍的 tie 全部算丢。
        beat.notes.clear();
        tie_dropped += static_cast<int>(
            std::count(tied_positions.begin(), tied_positions.end(), static_cast<uint8_t>(1)));
    }
    if (beat.notes.empty()) {
        beat.kind = BeatKind::kEmpty;
        beat.text = "?";
    }
}

} // namespace aiaomr::assemble::detail
