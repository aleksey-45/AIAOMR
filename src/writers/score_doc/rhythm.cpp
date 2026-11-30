#include "rhythm_internal.hpp"
#include "rhythm.hpp"

#include <algorithm>
#include <cmath>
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

namespace aiaomr::writers::detail {
namespace {

constexpr int kTicksPerQuarter = 960;

writers::NoteKind note_kind(const measure::TabNote& note, bool tie_in) {
    if (note.mute) {
        return NoteKind::kDead;
    }
    if (tie_in || note.tied) {
        return NoteKind::kTie;
    }
    return NoteKind::kNormal;
}

writers::SlideKind map_slide(measure::SlideKind kind) {
    switch (kind) {
    case measure::SlideKind::kShiftSlideTo:
        return writers::SlideKind::kShiftSlideTo;
    case measure::SlideKind::kLegatoSlideTo:
        return writers::SlideKind::kLegatoSlideTo;
    case measure::SlideKind::kOutDownwards:
        return writers::SlideKind::kOutDownwards;
    case measure::SlideKind::kOutUpwards:
        return writers::SlideKind::kOutUpwards;
    case measure::SlideKind::kIntoFromBelow:
        return writers::SlideKind::kIntoFromBelow;
    case measure::SlideKind::kIntoFromAbove:
        return writers::SlideKind::kIntoFromAbove;
    }
    return writers::SlideKind::kShiftSlideTo;
}

writers::Note to_writer_note(const measure::TabNote& note, bool tie_in) {
    writers::Note out;
    out.string = note.string;
    out.fret = note.fret;
    out.kind = note_kind(note, tie_in);
    if (note.slide_in.has_value()) {
        out.slides.push_back(map_slide(*note.slide_in));
    }
    if (note.slide_out.has_value()) {
        out.slides.push_back(map_slide(*note.slide_out));
    }
    return out;
}

// 匹配容差：0.75deg 比旧的 0.5deg 更宽容，配合单调 DP 减少“数字没符头”的漏配；
// 超过该距离不硬配，交给填充/丢弃分支并记 lossy。
double align_tolerance(double deg) { return 0.75 * deg; }

// 单调（保序、一对一）序列对齐：最大化命中列数，其次最小化距离。
// 只决定“列属于哪个 staff 事件”，不产生任何时值；事件可以没有列（合法），
// 列没有事件时走 fill_orphan 分支。
struct Alignment {
    std::vector<int> column_event; // -1 = 未命中
};

Alignment align_columns(const std::vector<RhythmEvent>& events,
                        const std::vector<double>& column_x, double tolerance) {
    // 只允许音符事件接数字：休止没有符头，不能承接 TAB 数字。
    std::vector<int> event_indices;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (!events[i].rest && events[i].duration_known) {
            event_indices.push_back(static_cast<int>(i));
        }
    }
    const std::size_t n = event_indices.size();
    const std::size_t m = column_x.size();
    Alignment result;
    result.column_event.assign(m, -1);
    if (n == 0 || m == 0) {
        return result;
    }
    // score = 命中数 * 1000 - 归一化距离；skip 得 0，同等命中数下优先近距离。
    struct Cell {
        int score{0};
        int prev_i{-1};
        int prev_j{-1};
        bool matched{false};
    };
    std::vector<std::vector<Cell>> dp(n + 1, std::vector<Cell>(m + 1));
    for (std::size_t i = 1; i <= n; ++i) {
        for (std::size_t j = 1; j <= m; ++j) {
            Cell best = dp[i - 1][j];
            const Cell& skip_column = dp[i][j - 1];
            if (skip_column.score > best.score) {
                best = skip_column;
            }
            const double dx =
                std::abs(events[static_cast<std::size_t>(event_indices[i - 1])].x -
                         column_x[j - 1]);
            if (dx <= tolerance) {
                Cell matched = dp[i - 1][j - 1];
                matched.score += 1000 - static_cast<int>(std::lround(1000.0 * dx / tolerance));
                matched.prev_i = static_cast<int>(i - 1);
                matched.prev_j = static_cast<int>(j - 1);
                matched.matched = true;
                if (matched.score > best.score) {
                    best = matched;
                }
            }
            dp[i][j] = best;
        }
    }
    std::size_t i = n;
    std::size_t j = m;
    while (i > 0 && j > 0) {
        const Cell& cell = dp[i][j];
        if (cell.matched && cell.prev_i == static_cast<int>(i - 1) &&
            cell.prev_j == static_cast<int>(j - 1)) {
            result.column_event[j - 1] = event_indices[i - 1];
            i = static_cast<std::size_t>(cell.prev_i);
            j = static_cast<std::size_t>(cell.prev_j);
            continue;
        }
        if (dp[i - 1][j].score == cell.score) {
            --i;
        } else {
            --j;
        }
    }
    return result;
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

int beat_unit_ticks(int beat_type) {
    if (beat_type <= 0 || (kTicksPerQuarter * 4) % beat_type != 0) {
        return 0;
    }
    const int ticks = (kTicksPerQuarter * 4) / beat_type;
    return duration_for_ticks(ticks).has_value() ? ticks : 0;
}

struct PlacedBeat {
    int tick{0};
    int ticks{0};
    Beat beat;
};

} // namespace

void build_cell_rhythm(const skeleton::SkeletonResult& skeleton,
                       const skeleton::MeasureCrop& crop, const measure::MeasureCell& cell,
                       const measure::StaffSymbols* symbols, RhythmBuild& build) {
    int bar_ticks = bar_ticks_for_crop(crop);
    if (bar_ticks <= 0) {
        // 拍号未知时 writer 已按 4/4 写出（time_signature_defaulted lossy），
        // 多小节休止/整小节休止按同一默认拍号配平时值，不另猜拍号。
        bar_ticks = 3840;
    }
    if (crop.multi_rest_count > 1) {
        if (const auto rest = whole_bar_rest(bar_ticks); rest.has_value()) {
            build.beats_by_display[crop.index] = std::vector<Beat>{*rest};
        } else {
            build.lossy_reasons.push_back(
                {"multi_rest_beat_unsupported",
                 "measure " + std::to_string(crop.index) + ": 多小节休止的整小节休止时值无法表达"});
        }
        return;
    }
    if (symbols == nullptr || !cell.measure.has_value()) {
        return;
    }
    const measure::MeasureData& data = *cell.measure;
    if (data.abstain.has_value()) {
        return;
    }
    const measure::RestData* rests = cell.rests.has_value() ? &*cell.rests : nullptr;
    int unknown_heads = 0;
    int double_dots = 0;
    const std::vector<RhythmEvent> events =
        collect_events(skeleton, crop, *symbols, rests, &unknown_heads, &double_dots);
    if (events.empty()) {
        return;
    }
    const double deg = crop.deg > 0.0f ? crop.deg : 17.0;
    const double tolerance = align_tolerance(deg);

    std::vector<double> column_x;
    column_x.reserve(data.columns.size());
    for (const measure::TabColumn& column : data.columns) {
        column_x.push_back(tab_column_page_x(crop, column.x_ratio));
    }
    const Alignment alignment = align_columns(events, column_x, tolerance);
    std::vector<std::vector<int>> columns_of_event(events.size());
    std::vector<int> unmatched_columns;
    for (std::size_t column_index = 0; column_index < alignment.column_event.size();
         ++column_index) {
        const int event_index = alignment.column_event[column_index];
        if (event_index < 0) {
            unmatched_columns.push_back(static_cast<int>(column_index));
        } else {
            columns_of_event[static_cast<std::size_t>(event_index)].push_back(
                static_cast<int>(column_index));
        }
    }

    // 事件 → beat（沿用 staff 时值）；事件没有列是合法的，写 kEmpty 占位。
    std::vector<PlacedBeat> placed;
    placed.reserve(events.size() + unmatched_columns.size());
    std::map<int, int> event_tick; // event index → 起始 tick（供填充插值）
    std::vector<writers::Note> previous_notes;
    int tick = 0;
    for (std::size_t event_index = 0; event_index < events.size(); ++event_index) {
        const RhythmEvent& event = events[event_index];
        if (!event.duration_known) {
            // 时值读不出（如实心符头无符干、双附点）：不产 beat，写层按合计不符/空小节报 lossy。
            continue;
        }
        const int ticks = duration_ticks(event.duration, event.dotted);
        Beat beat = beat_from_event(event);
        if (event.rest) {
            placed.push_back(PlacedBeat{tick, ticks, std::move(beat)});
            tick += ticks;
            continue;
        }
        event_tick[static_cast<int>(event_index)] = tick;
        const std::vector<int>& columns = columns_of_event[event_index];
        if (columns.empty()) {
            if (event.tie_in && !previous_notes.empty()) {
                // 连音（tie）延续：TAB 不重复写数字，音高沿用前一事件并标 tie。
                for (writers::Note note : previous_notes) {
                    note.kind = NoteKind::kTie;
                    beat.notes.push_back(std::move(note));
                }
            } else {
                // 有符头但 TAB 列没对上：时值保留，音高未知 → empty beat 占位（完全合法）。
                beat.kind = BeatKind::kEmpty;
                beat.text = "?";
            }
            placed.push_back(PlacedBeat{tick, ticks, std::move(beat)});
            previous_notes = placed.back().beat.notes;
            tick += ticks;
            continue;
        }
        int tie_dropped = 0;
        for (const int column_index : columns) {
            const measure::TabColumn& column =
                data.columns[static_cast<std::size_t>(column_index)];
            for (const measure::TabNote& note : column.notes) {
                writers::Note out = to_writer_note(note, false);
                if (event.tie_in || note.tied) {
                    // tie 必须与前一同弦音同品；对不上说明连音弧配对/归属有误，
                    // 宁可降成普通音并记 lossy，也不写出坏 tie。
                    int previous = -1;
                    for (const writers::Note& prior : previous_notes) {
                        if (prior.string == note.string) {
                            previous = prior.fret;
                            break;
                        }
                    }
                    if (previous == note.fret) {
                        out.kind = NoteKind::kTie;
                        out.slides.clear();
                    } else {
                        out.kind = note.mute ? NoteKind::kDead : NoteKind::kNormal;
                        ++tie_dropped;
                    }
                }
                beat.notes.push_back(std::move(out));
            }
        }
        if (beat.notes.empty()) {
            beat.kind = BeatKind::kEmpty;
            beat.text = "?";
        }
        if (tie_dropped > 0) {
            build.lossy_reasons.push_back(
                {"tie_dropped", "measure " + std::to_string(crop.index) + ": " +
                                    std::to_string(tie_dropped) +
                                    " 个 tie 与前一同弦音不同品，已降为普通音"});
        }
        previous_notes = beat.notes;
        placed.push_back(PlacedBeat{tick, ticks, std::move(beat)});
        tick += ticks;
    }

    // 列没有符头：允许按拍号网格补一个“符合节拍”的 beat（唯一被批准的补写）；
    // 其余情况（无拍号/与已有 beat 冲突/落在休止上）一律丢弃并记 lossy。
    const int unit_ticks = beat_unit_ticks(crop.time_beat_type);
    const std::optional<DurationValue> unit_duration =
        unit_ticks > 0 ? duration_for_ticks(unit_ticks) : std::nullopt;
    std::vector<std::pair<double, int>> matched_x_tick; // (事件 x, 起始 tick)
    for (std::size_t event_index = 0; event_index < events.size(); ++event_index) {
        if (events[event_index].rest || !events[event_index].duration_known) {
            continue;
        }
        if (columns_of_event[event_index].empty()) {
            continue;
        }
        matched_x_tick.emplace_back(events[event_index].x,
                                    event_tick[static_cast<int>(event_index)]);
    }
    MeasureAlignment diagnostic;
    diagnostic.measure_index = crop.index;
    diagnostic.bar_ticks = bar_ticks;
    diagnostic.events_without_columns = 0;
    for (std::size_t event_index = 0; event_index < events.size(); ++event_index) {
        if (!events[event_index].rest && events[event_index].duration_known &&
            columns_of_event[event_index].empty()) {
            ++diagnostic.events_without_columns;
        }
    }
    for (const int column_index : unmatched_columns) {
        const double x = column_x[static_cast<std::size_t>(column_index)];
        bool over_rest = false;
        for (const RhythmEvent& event : events) {
            if (event.rest && std::abs(event.x - x) <= tolerance) {
                over_rest = true;
                break;
            }
        }
        AlignedColumn record;
        record.x = x;
        record.status = "dropped";
        if (over_rest) {
            ++diagnostic.columns_dropped;
            build.lossy_reasons.push_back(
                {"column_over_rest", "measure " + std::to_string(crop.index) +
                                         ": TAB 数字落在休止符位置，未写出（证据冲突）"});
            diagnostic.columns.push_back(std::move(record));
            continue;
        }
        if (!unit_duration.has_value() || matched_x_tick.empty()) {
            ++diagnostic.columns_dropped;
            build.lossy_reasons.push_back(
                {"column_no_head", "measure " + std::to_string(crop.index) +
                                       ": TAB 数字无符头且无法按拍号补拍，未写出"});
            diagnostic.columns.push_back(std::move(record));
            continue;
        }
        // x → tick 线性插值（以已匹配事件为锚点），再吸附到拍网格。
        double interpolated = -1.0;
        if (matched_x_tick.size() == 1) {
            const auto& [anchor_x, anchor_tick] = matched_x_tick.front();
            interpolated = anchor_tick + (x - anchor_x) / (0.5 * deg) * unit_ticks;
        } else {
            for (std::size_t k = 1; k < matched_x_tick.size(); ++k) {
                const auto& left = matched_x_tick[k - 1];
                const auto& right = matched_x_tick[k];
                if (x >= left.first && x <= right.first && right.first > left.first) {
                    const double t = (x - left.first) / (right.first - left.first);
                    interpolated = left.second + t * (right.second - left.second);
                    break;
                }
            }
            if (interpolated < 0.0) {
                // 落在锚点区间外：用最近锚点外推一拍，再吸附。
                const auto& anchor = x < matched_x_tick.front().first ? matched_x_tick.front()
                                                                     : matched_x_tick.back();
                const double direction = x < anchor.first ? -1.0 : 1.0;
                interpolated =
                    anchor.second + direction * std::abs(x - anchor.first) / (0.5 * deg) * unit_ticks;
            }
        }
        int slot = static_cast<int>(std::lround(interpolated / unit_ticks)) * unit_ticks;
        slot = std::max(0, std::min(slot, std::max(0, bar_ticks - unit_ticks)));
        bool collision = false;
        int containing = -1;
        for (std::size_t placed_index = 0; placed_index < placed.size(); ++placed_index) {
            const PlacedBeat& existing = placed[placed_index];
            const int end = existing.tick + existing.ticks;
            const bool overlap = slot < end && existing.tick < slot + unit_ticks;
            if (!overlap) {
                continue;
            }
            collision = true;
            if (slot >= existing.tick && slot < end) {
                containing = static_cast<int>(placed_index);
            }
        }
        if (collision) {
            if (containing >= 0) {
                // 数字落在某个已有 beat 的时间窗内：当作该 beat 的和弦音（不发明时值）。
                Beat& target = placed[static_cast<std::size_t>(containing)].beat;
                if (target.kind == BeatKind::kEmpty) {
                    target.kind = BeatKind::kNormal;
                    target.text.clear();
                }
                for (const measure::TabNote& note :
                     data.columns[static_cast<std::size_t>(column_index)].notes) {
                    target.notes.push_back(to_writer_note(note, false));
                }
                record.status = "chord_merged";
                record.tick = placed[static_cast<std::size_t>(containing)].tick;
                diagnostic.columns.push_back(std::move(record));
            } else {
                ++diagnostic.columns_dropped;
                build.lossy_reasons.push_back(
                    {"column_no_head", "measure " + std::to_string(crop.index) +
                                           ": TAB 数字与已有 beat 时值冲突，未写出"});
                diagnostic.columns.push_back(std::move(record));
            }
            continue;
        }
        Beat beat;
        beat.duration = *unit_duration;
        beat.kind = BeatKind::kNormal;
        for (const measure::TabNote& note :
             data.columns[static_cast<std::size_t>(column_index)].notes) {
            beat.notes.push_back(to_writer_note(note, false));
        }
        if (beat.notes.empty()) {
            beat.kind = BeatKind::kEmpty;
            beat.text = "?";
        }
        placed.push_back(PlacedBeat{slot, unit_ticks, std::move(beat)});
        record.status = "filled";
        record.tick = slot;
        ++diagnostic.columns_filled;
        diagnostic.columns.push_back(std::move(record));
        build.lossy_reasons.push_back(
            {"beat_filled_for_orphan_column",
             "measure " + std::to_string(crop.index) + ": TAB 数字无符头，按拍号网格补 1 拍"});
    }

    if (!placed.empty()) {
        std::stable_sort(placed.begin(), placed.end(),
                         [](const PlacedBeat& left, const PlacedBeat& right) {
                             return left.tick < right.tick;
                         });
        std::vector<Beat> beats;
        beats.reserve(placed.size());
        int beats_ticks = 0;
        for (PlacedBeat& item : placed) {
            beats_ticks += item.ticks;
            beats.push_back(std::move(item.beat));
        }
        build.beats_by_display[crop.index] = std::move(beats);
        diagnostic.beats_ticks = beats_ticks;
    }
    build.alignment.push_back(std::move(diagnostic));

    const int kept_columns =
        static_cast<int>(column_x.size()) - static_cast<int>(unmatched_columns.size());
    if (kept_columns < 0) {
        return;
    }
    if (unknown_heads > 0) {
        build.lossy_reasons.push_back(
            {"rhythm_unknown_duration", "measure " + std::to_string(crop.index) + ": " +
                                            std::to_string(unknown_heads) +
                                            " 个符头时值读不出，未写出"});
    }
    if (double_dots > 0) {
        build.lossy_reasons.push_back({"rhythm_double_dot", "measure " +
                                                                std::to_string(crop.index) + ": " +
                                                                std::to_string(double_dots) +
                                                                " 个双附点时值暂不支持，未写出"});
    }
}

RhythmBuild build_rhythm(const skeleton::SkeletonResult& skeleton,
                         const measure::MeasureResult& measures,
                         const std::vector<measure::StaffSymbols>& staff_symbols) {
    RhythmBuild build;
    std::map<int, const measure::StaffSymbols*> symbols_by_index;
    for (const measure::StaffSymbols& symbols : staff_symbols) {
        symbols_by_index[symbols.index] = &symbols;
    }
    std::map<int, const measure::MeasureCell*> cells_by_index;
    for (const measure::MeasureCell& cell : measures.cells) {
        cells_by_index[cell.index()] = &cell;
    }
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto cell_it = cells_by_index.find(crop.index);
        if (cell_it == cells_by_index.end()) {
            continue;
        }
        const auto symbols_it = symbols_by_index.find(crop.index);
        build_cell_rhythm(skeleton, crop, *cell_it->second,
                          symbols_it == symbols_by_index.end() ? nullptr : symbols_it->second,
                          build);
    }
    return build;
}

} // namespace aiaomr::writers::detail
