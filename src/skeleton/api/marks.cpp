#include "internal.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// skeleton meta 落表：系统局部结构记号 → 全曲 barline/repeat/ending/navigation 表；
// 拍号逐小节传播并重建变更点表。语义见 docs/spec/skeleton_spec.md §3。

namespace aiaomr::skeleton::detail {
namespace {

int to_global_box(const std::vector<int>& box_global, int box) {
    if (box < 0 || static_cast<std::size_t>(box) >= box_global.size()) {
        return 0;
    }
    return box_global[static_cast<std::size_t>(box)];
}

// warning 的 where：取该显示格裁片框（已裁 header/边界装饰，仅作定位参考）。
std::optional<common::Rect> measure_where(const SkeletonResult& result, int measure) {
    for (const MeasureCrop& crop : result.measures) {
        if (crop.index == measure) {
            return crop.box;
        }
    }
    return std::nullopt;
}

} // namespace

// 系统局部记号 → 全曲显示格编号（SkeletonResult 只存全局编号）。
void map_system_marks(SkeletonResult& result, const StructureMarks& marks,
                      const std::vector<int>& box_global) {
    for (const BarlineHit& hit : marks.barlines) {
        const int measure = to_global_box(box_global, hit.box);
        if (measure <= 0) {
            continue;
        }
        // left_edge=true 是该格左缘（反复段起始 |:）→ side=start；否则右缘 → side=end。
        result.meta.barlines.push_back(
            {measure, hit.kind, hit.left_edge ? BarlineSide::kStart : BarlineSide::kEnd});
    }
    for (const RepeatHit& hit : marks.repeats) {
        const int measure = to_global_box(box_global, hit.box);
        if (measure > 0) {
            result.meta.repeat_counts.push_back({measure, hit.times});
        }
    }
    for (const EndingHit& hit : marks.endings) {
        const int from = to_global_box(box_global, hit.from_box);
        int to = to_global_box(box_global, hit.to_box);
        if (to <= 0) {
            to = from;
        }
        if (from > 0) {
            result.meta.endings.push_back({from, to, hit.pass});
        }
    }
    for (const NavigationHit& hit : marks.navigations) {
        const int measure = to_global_box(box_global, hit.box);
        if (measure > 0) {
            result.meta.navigations.push_back({measure, hit.kind});
        }
    }
    for (const TempoText& hit : marks.tempo_text) {
        const int measure = to_global_box(box_global, hit.box);
        if (measure <= 0) {
            continue;
        }
        for (MeasureCrop& crop : result.measures) {
            if (crop.index != measure) {
                continue;
            }
            crop.glyph_exclusions.push_back(common::Rect{
                hit.area.x - crop.box.x, hit.area.y - crop.box.y, hit.area.width, hit.area.height});
            break;
        }
    }
}

void normalize_barlines(SkeletonResult& result) {
    std::vector<BarlineMark>& barlines = result.meta.barlines;
    // 确定顺序：measure → side（start 先）→ kind。旧实现只按系统内 box 顺序，跨系统/同格
    // 两条记录的先后不稳定；排序后 JSON 可 diff。
    std::stable_sort(barlines.begin(), barlines.end(),
                     [](const BarlineMark& a, const BarlineMark& b) {
                         if (a.measure != b.measure) {
                             return a.measure < b.measure;
                         }
                         if (a.side != b.side) {
                             return static_cast<int>(a.side) < static_cast<int>(b.side);
                         }
                         return static_cast<int>(a.kind) < static_cast<int>(b.kind);
                     });
    // 同一 (measure, side, kind) 只留一条（映射重复/多系统边界重叠时去重）。
    barlines.erase(std::unique(barlines.begin(), barlines.end(),
                               [](const BarlineMark& a, const BarlineMark& b) {
                                   return a.measure == b.measure && a.side == b.side &&
                                          a.kind == b.kind;
                               }),
                   barlines.end());

    // 反复自洽检查（只告警不失败）：start 入栈、end 出栈；:|: 结账后在同一 measure 重新开账。
    std::vector<int> open_starts;
    for (const BarlineMark& mark : barlines) {
        switch (mark.kind) {
        case BarlineKind::kRepeatStart:
            open_starts.push_back(mark.measure);
            break;
        case BarlineKind::kRepeatEnd:
            if (!open_starts.empty()) {
                open_starts.pop_back();
            } else {
                result.warnings.push_back({"repeat_unclosed",
                                           "repeat_end at measure " + std::to_string(mark.measure) +
                                               " without matching repeat_start",
                                           measure_where(result, mark.measure)});
            }
            break;
        case BarlineKind::kRepeatBoth:
            if (!open_starts.empty()) {
                open_starts.pop_back();
            } else {
                result.warnings.push_back({"repeat_unclosed",
                                           "repeat_both at measure " +
                                               std::to_string(mark.measure) +
                                               " without matching repeat_start",
                                           measure_where(result, mark.measure)});
            }
            open_starts.push_back(mark.measure + 1);
            break;
        default:
            break;
        }
    }
    for (const int measure : open_starts) {
        result.warnings.push_back(
            {"repeat_unclosed",
             "repeat_start at measure " + std::to_string(measure) +
                 " has no matching repeat_end (page/video range may be truncated)",
             measure_where(result, measure)});
    }
}

// 逐小节传播拍号：header（系统首格）> 变更事件（最高置信）> 继承上一格；未知保持 0。
void propagate_time_signatures(SkeletonResult& result, const std::vector<HeaderRef>& headers,
                               bool emit_warnings) {
    std::map<int, TimeSignature> header_times;
    for (const HeaderRef& ref : headers) {
        const RowHeader& header = ref.header.first_staff_row();
        if (header.time_explicit && header.beats > 0 && header.beat_type > 0) {
            header_times[ref.measure] = TimeSignature{ref.measure, header.beats, header.beat_type};
        }
    }
    std::map<int, std::vector<const TimeSigEvent*>> events;
    for (const TimeSigEvent& event : result.meta.time_sig_events) {
        if (event.beats > 0 && event.beat_type > 0) {
            events[event.measure].push_back(&event);
        }
    }
    int beats = 0;
    int beat_type = 0;
    for (MeasureCrop& measure : result.measures) {
        const auto header_it = header_times.find(measure.index);
        const auto event_it = events.find(measure.index);
        if (header_it != header_times.end()) {
            beats = header_it->second.beats;
            beat_type = header_it->second.beat_type;
            measure.time_source = TimeSigSource::kHeader;
            if (event_it != events.end()) {
                for (const TimeSigEvent* event : event_it->second) {
                    if (event->beats == beats && event->beat_type == beat_type) {
                        continue;
                    }
                    const char* code = event->source == TimeSigSource::kCourtesy
                                           ? "time_signature_courtesy_conflict"
                                           : "time_signature_header_conflict";
                    if (emit_warnings) {
                        result.warnings.push_back(
                            {code, "time signature event disagrees with header; header wins",
                             event->box});
                    }
                }
            }
        } else if (event_it != events.end()) {
            const TimeSigEvent* best = event_it->second.front();
            for (const TimeSigEvent* event : event_it->second) {
                if (event->confidence > best->confidence) {
                    best = event;
                }
            }
            beats = best->beats;
            beat_type = best->beat_type;
            measure.time_source = best->source;
            for (const TimeSigEvent* event : event_it->second) {
                if (event != best && (event->beats != beats || event->beat_type != beat_type)) {
                    if (emit_warnings) {
                        result.warnings.push_back(
                            {"time_signature_event_conflict",
                             "multiple time signature events at one measure; highest confidence "
                             "wins",
                             event->box});
                    }
                }
            }
        } else {
            measure.time_source = TimeSigSource::kInherit;
        }
        measure.time_beats = beats;
        measure.time_beat_type = beat_type;
    }
    // 变更点表：首值 + 值变化点（含中途变更；无 header 的系统由事件/继承补齐）。
    std::vector<TimeSignature> times;
    int prev_beats = 0;
    int prev_type = 0;
    for (const MeasureCrop& measure : result.measures) {
        if (measure.time_beats <= 0 || measure.time_beat_type <= 0) {
            continue;
        }
        if (times.empty() || measure.time_beats != prev_beats ||
            measure.time_beat_type != prev_type) {
            times.push_back({measure.index, measure.time_beats, measure.time_beat_type});
            prev_beats = measure.time_beats;
            prev_type = measure.time_beat_type;
        }
    }
    result.meta.time_signatures = std::move(times);
}

} // namespace aiaomr::skeleton::detail
