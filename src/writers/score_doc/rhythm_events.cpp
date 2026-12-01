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

std::optional<DurationValue> duration_for_ticks(int ticks) {
    switch (ticks) {
    case 3840:
        return DurationValue::kWhole;
    case 1920:
        return DurationValue::kHalf;
    case 960:
        return DurationValue::kQuarter;
    case 480:
        return DurationValue::kEighth;
    case 240:
        return DurationValue::kSixteenth;
    case 120:
        return DurationValue::kThirtySecond;
    case 60:
        return DurationValue::kSixtyFourth;
    default:
        return std::nullopt;
    }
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

int staff_width(const skeleton::MeasureCrop& crop) {
    if (!crop.staff_image.empty()) {
        return crop.staff_image.width;
    }
    if (!crop.staff_local_box.empty()) {
        return crop.staff_local_box.width;
    }
    return crop.image.width;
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

std::vector<RhythmEvent> collect_events(const skeleton::SkeletonResult& skeleton,
                                        const skeleton::MeasureCrop& crop,
                                        const measure::StaffSymbols& symbols,
                                        const measure::RestData* rests, int* unknown_heads,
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
        event.tie_in = false;
        if (!duration.has_value()) {
            event.duration_known = false;
            ++(*unknown_heads);
        } else {
            event.duration = *duration;
        }
        int dots = 0;
        for (const int head_index : heads) {
            consumed[static_cast<std::size_t>(head_index)] = true;
            const measure::NoteHead& head = symbols.noteheads[static_cast<std::size_t>(head_index)];
            dots = std::max(dots, confirmed_dot_count(symbols, head_index, deg));
        }
        for (const measure::ConnectorMark& connector : symbols.connectors) {
            if (connector.kind != "tie") {
                continue;
            }
            if (std::find(heads.begin(), heads.end(), connector.to_head) != heads.end()) {
                event.tie_in = true;
            }
        }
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
        event.x = staff_page_x(crop, head.cx);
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
            event.x = staff_page_x(crop, rest.x_ratio * staff_width(crop));
            if (rest.full_bar) {
                const int bar_ticks = measure_ticks(crop.time_beats, crop.time_beat_type);
                if (const auto whole = duration_for_ticks(bar_ticks); whole.has_value()) {
                    event.duration = *whole;
                    event.dotted = false;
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

} // namespace aiaomr::writers::detail
