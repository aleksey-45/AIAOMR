#include "rhythm_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::writers::detail {
namespace {

constexpr int kTicksPerQuarter = 960;

int duration_ticks_impl(DurationValue value, bool dotted) {
    const int base = (kTicksPerQuarter * 4) / static_cast<int>(value);
    return dotted ? base * 3 / 2 : base;
}

int measure_ticks(int beats, int beat_type) {
    if (beats <= 0 || beat_type <= 0 || (kTicksPerQuarter * 4) % beat_type != 0) {
        return 0;
    }
    return beats * ((kTicksPerQuarter * 4) / beat_type);
}

bool has_multi_staff_row(const skeleton::MeasureCrop& crop) {
    int staff_rows = 0;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (row.kind == skeleton::RowKind::kStaff && row.lines.size() >= 2) {
            ++staff_rows;
        }
    }
    return staff_rows > 1;
}

double staff_page_x(const skeleton::MeasureCrop& crop, double local_x) {
    // 单 staff 行：symbol 坐标相对 staff_image（或 image 的 staff_local_box 裁片）；
    // 多行系统已把行偏移换算回裁片坐标（见 review_page_build staff_frame_of）。
    const double origin = has_multi_staff_row(crop) || crop.staff_local_box.empty()
                              ? 0.0
                              : static_cast<double>(crop.staff_local_box.x);
    return static_cast<double>(crop.box.x) + origin + local_x;
}

double tab_page_x(const skeleton::MeasureCrop& crop, double x_ratio) {
    const int origin = crop.tab_local_box.empty() ? 0 : crop.tab_local_box.x;
    const int width =
        !crop.tab_image.empty()
            ? crop.tab_image.width
            : (crop.tab_local_box.empty() ? crop.image.width : crop.tab_local_box.width);
    return static_cast<double>(crop.box.x + origin) + x_ratio * width;
}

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

int confirmed_dot_count(const measure::StaffSymbols& symbols, int head_index, double deg) {
    const measure::NoteHead& head = symbols.noteheads[static_cast<std::size_t>(head_index)];
    const double right = static_cast<double>(head.box.x + head.box.width);
    // 附点直径相对符头宽高约 0.3–0.45；3–5px 的梁边碎屑只占 0.2 以下，按比例滤掉。
    const double min_dot_width = 0.25 * static_cast<double>(std::max(1, head.box.width));
    const double min_dot_height = 0.25 * static_cast<double>(std::max(1, head.box.height));
    int count = 0;
    for (const measure::DotMark& dot : symbols.dots) {
        if (dot.notehead_index != head_index) {
            continue;
        }
        if (static_cast<double>(dot.box.width) < min_dot_width ||
            static_cast<double>(dot.box.height) < min_dot_height) {
            continue;
        }
        // 附点必须紧贴符头右侧（0–0.7deg）且纵向接近符头中心；梁边/噪声小点不算。
        const double dx = static_cast<double>(dot.center_x) - right;
        const double dy = std::abs(static_cast<double>(dot.center_y) - head.cy);
        if (dx >= -2.0 && dx <= 0.7 * deg && dy <= 0.8 * deg) {
            ++count;
        }
    }
    return count;
}

} // namespace

int duration_ticks(DurationValue value, bool dotted) {
    return duration_ticks_impl(value, dotted);
}

int bar_ticks_for_crop(const skeleton::MeasureCrop& crop) {
    return measure_ticks(crop.time_beats, crop.time_beat_type);
}

double tab_column_page_x(const skeleton::MeasureCrop& crop, double x_ratio) {
    return tab_page_x(crop, x_ratio);
}

std::vector<RhythmEvent> collect_events(const skeleton::MeasureCrop& crop,
                                        const measure::StaffSymbols& symbols,
                                        const measure::RestData* rests,
                                        const PitchContext& pitch_context, int* unknown_heads,
                                        int* double_dots) {
    std::vector<RhythmEvent> events;
    const double deg = crop.deg > 0.0f ? crop.deg : 17.0;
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
        event.heads = heads;
        event.x = staff_page_x(crop, first.cx);
        event.pitches.reserve(heads.size());
        for (const int head_index : heads) {
            event.pitches.push_back(
                staff_head_pitch(head_index, symbols, pitch_context).value_or(-1));
        }
        if (!duration.has_value()) {
            event.duration_known = false;
            ++(*unknown_heads);
        } else {
            event.duration = *duration;
        }
        int dots = 0;
        for (const int head_index : heads) {
            consumed[static_cast<std::size_t>(head_index)] = true;
            dots = std::max(dots, confirmed_dot_count(symbols, head_index, deg));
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
            ++(*double_dots);
            event.duration_known = false;
        } else {
            event.dotted = dots == 1;
        }
        events.push_back(std::move(event));
    }
    // 没有符干的符头：空心=全音符；实心=时值未知（符干漏检，不猜）。
    for (std::size_t index = 0; index < symbols.noteheads.size(); ++index) {
        if (consumed[index]) {
            continue;
        }
        const measure::NoteHead& head = symbols.noteheads[index];
        RhythmEvent event;
        event.heads.push_back(static_cast<int>(index));
        event.pitches.push_back(
            staff_head_pitch(static_cast<int>(index), symbols, pitch_context).value_or(-1));
        event.x = staff_page_x(crop, head.cx);
        // 无符干符头没有 stem 可挂 head 列表，同样要扫 tie 弧连入（跳过会静默丢 tie）。
        for (const measure::ConnectorMark& connector : symbols.connectors) {
            if (connector.kind == "tie" && connector.to_head == static_cast<int>(index)) {
                event.tie_in_heads.push_back(0);
                event.tie_in = true;
                break;
            }
        }
        if (head.fill == measure::NoteHeadFill::kHollow) {
            event.duration = DurationValue::kWhole;
        } else {
            event.duration_known = false;
            ++(*unknown_heads);
        }
        if (head.dot_count >= 2) {
            ++(*double_dots);
            event.duration_known = false;
        } else {
            event.dotted = confirmed_dot_count(symbols, static_cast<int>(index), deg) > 0;
        }
        events.push_back(std::move(event));
    }
    if (rests != nullptr) {
        for (std::size_t index = 0; index < rests->rests.size(); ++index) {
            const measure::StaffRest& rest = rests->rests[index];
            const auto duration = rest_kind_duration(rest.kind);
            if (!duration.has_value()) {
                continue;
            }
            RhythmEvent event;
            event.rest = true;
            // rest.box 已在裁片坐标；x_ratio 只用于 TAB 列对齐，不参与休止定位。
            event.x = static_cast<double>(crop.box.x) + rest.box.x + rest.box.width / 2.0;
            if (rest.full_bar) {
                const int bar_ticks = measure_ticks(crop.time_beats, crop.time_beat_type);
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
    std::sort(events.begin(), events.end(),
              [](const RhythmEvent& left, const RhythmEvent& right) { return left.x < right.x; });
    return events;
}

Beat beat_from_event(const RhythmEvent& event) {
    Beat beat;
    beat.duration = event.duration;
    beat.dotted = event.dotted;
    if (event.rest) {
        beat.kind = BeatKind::kRest;
    }
    return beat;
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

std::optional<int> predecessor_fret(const std::vector<writers::Note>& previous_notes, int string) {
    for (const writers::Note& prior : previous_notes) {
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
                                     const std::vector<writers::Note>& previous_notes) {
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

int match_tie_predecessor(int pitch, const std::vector<writers::Note>& previous_notes,
                          const std::vector<uint8_t>& used, const std::vector<int>& tuning) {
    if (pitch >= 0) {
        for (std::size_t prior = 0; prior < previous_notes.size(); ++prior) {
            if (used[prior] != 0 || previous_notes[prior].kind == NoteKind::kDead) {
                continue;
            }
            const writers::Note& note = previous_notes[prior];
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

} // namespace aiaomr::writers::detail
