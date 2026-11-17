// M3c 事件装配：把几何检测结果合成 RhythmEvent（和弦/休止/附点/连音弧/裁片切头恢复），
// 判状态（ok/abstain/unsupported），累加 onset，并序列化。编排在 rhythm.cpp。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure {
namespace detail {

namespace {

namespace rt = rhythm;

using common::Rect;

// 事件按统一时值单位落成临时结构，最后排序/累加 onset 再转成 RhythmEvent。
struct RawEvent {
    int x_center{0};
    int duration_ticks{0};
    int flags{0};
    bool beamed{false};
    bool rest{false};
    bool dotted{false};
    bool whole{false};
    bool head_clipped{false};
    bool tie_in{false};
    bool tie_out{false};
    double confidence{1.0};
    Rect head_box;
    std::vector<Rect> head_boxes;
    Rect stem_box;
    Rect flag_box;
    Rect dot_box;
    int primary_head{-1};
};

int duration_from_flags(int ticks_per_beat, int flags) {
    switch (flags) {
        case 0:
            return ticks_per_beat;          // 四分
        case 1:
            return ticks_per_beat / 2;      // 八分
        case 2:
            return ticks_per_beat / 4;      // 十六分
        case 3:
            return ticks_per_beat / 8;      // 三十二分
        default:
            return 0;
    }
}

// 共享符干的多个符头 = 一个和弦事件（符头填充状态决定四分/二分/全音符）。
void append_stem_events(const std::vector<HeadCandidate>& heads,
                        const std::vector<StemCandidate>& stems, const StaffContext& staff,
                        bool& flag_unknown, std::vector<RawEvent>& events,
                        std::vector<int>& head_event) {
    for (const StemCandidate& stem : stems) {
        if (stem.heads.empty()) {
            continue;
        }
        RawEvent event;
        int sum_x = 0;
        bool any_filled = false;
        for (const int head_index : stem.heads) {
            const HeadCandidate& head = heads[static_cast<std::size_t>(head_index)];
            head_event[static_cast<std::size_t>(head_index)] = static_cast<int>(events.size());
            event.head_boxes.push_back(head.box);
            sum_x += rect_center_x_px(head.box);
            any_filled = any_filled || head.filled;
        }
        event.primary_head = stem.heads.front();
        event.x_center = sum_x / static_cast<int>(stem.heads.size());
        event.head_box = heads[static_cast<std::size_t>(stem.heads.front())].box;
        event.stem_box =
            Rect{round_to_int(stem.x) - 1, stem.top, 3, stem.bottom - stem.top + 1};
        if (!any_filled) {
            // 空心有干 = 二分音符（全音符不带符干）；符尾/横梁对空心音符无意义。
            event.duration_ticks = staff.ticks_per_beat * 2;
            event.confidence = 0.85;
        } else if (stem.beamed) {
            event.flags = stem.beam_layers;
            event.beamed = true;
            event.duration_ticks = duration_from_flags(staff.ticks_per_beat, event.flags);
            event.confidence = 0.90;
        } else if (stem.flag_hooks >= 0) {
            event.flags = stem.flag_hooks;
            event.duration_ticks = duration_from_flags(staff.ticks_per_beat, event.flags);
            event.flag_box = stem.flag_box;
            event.confidence = 0.85;
        } else {
            flag_unknown = true;   // 符尾钩数认不准：时值判不出，整格 abstain
            event.confidence = 0.40;
        }
        events.push_back(std::move(event));
    }
}

// 无符干的空心符头 = 全音符；实心无符干 = 判不准（不猜时值）。
void append_whole_events(const std::vector<HeadCandidate>& heads, const StaffContext& staff,
                         bool& unattached_head, std::vector<RawEvent>& events,
                         std::vector<int>& head_event) {
    for (int head_index = 0; head_index < static_cast<int>(heads.size()); ++head_index) {
        const HeadCandidate& head = heads[static_cast<std::size_t>(head_index)];
        if (head.stem >= 0) {
            continue;
        }
        if (head.filled) {
            unattached_head = true;
            continue;
        }
        RawEvent event;
        event.x_center = rect_center_x_px(head.box);
        event.head_box = head.box;
        event.head_boxes.push_back(head.box);
        event.duration_ticks = static_cast<double>(head.box.width) >=
                                       rt::kHeadWholeWidthDeg * staff.deg
                                   ? staff.bar_ticks
                                   : staff.ticks_per_beat * 2;
        event.whole = event.duration_ticks == staff.bar_ticks;
        event.confidence = event.whole ? 0.80 : 0.55;
        head_event[static_cast<std::size_t>(head_index)] = static_cast<int>(events.size());
        events.push_back(std::move(event));
    }
}

// 被裁片切掉符头的符干：有横梁/符尾 + 端点贴搜索带边缘 = 可恢复的符头（位置由符干+偏移估）。
void append_clipped_head_events(const std::vector<StemCandidate>& stems,
                                const StaffContext& staff, bool& flag_unknown,
                                std::vector<RawEvent>& events) {
    for (const StemCandidate& stem : stems) {
        if (!stem.heads.empty() || !stem.direction_known ||
            (!stem.beamed && stem.flag_hooks <= 0)) {
            continue;
        }
        const bool clipped_top =
            static_cast<double>(stem.raw_top) <=
            static_cast<double>(staff.stem_band.y0) + rt::kStemEdgeClipDeg * staff.deg;
        const bool clipped_bottom =
            static_cast<double>(stem.raw_bottom) >=
            static_cast<double>(staff.stem_band.y1) - rt::kStemEdgeClipDeg * staff.deg;
        if (!clipped_top && !clipped_bottom) {
            continue;
        }
        RawEvent event;
        const double offset = stem.direction_up ? -rt::kStemHeadOffsetDeg * staff.deg
                                                : rt::kStemHeadOffsetDeg * staff.deg;
        event.x_center = round_to_int(stem.x + offset);
        event.head_clipped = true;
        event.confidence = 0.50;
        if (stem.beamed) {
            event.flags = stem.beam_layers;
            event.beamed = true;
            event.duration_ticks = duration_from_flags(staff.ticks_per_beat, event.flags);
        } else if (stem.flag_hooks >= 0) {
            event.flags = stem.flag_hooks;
            event.duration_ticks = duration_from_flags(staff.ticks_per_beat, event.flags);
        } else {
            flag_unknown = true;
        }
        const double head_y = stem.direction_up ? static_cast<double>(stem.bottom)
                                                : static_cast<double>(stem.top);
        event.head_box = Rect{event.x_center - px_of(0.5, staff.deg),
                              round_to_int(head_y) - px_of(0.4, staff.deg),
                              px_of(1.0, staff.deg), px_of(0.8, staff.deg)};
        event.stem_box =
            Rect{round_to_int(stem.x) - 1, stem.top, 3, stem.bottom - stem.top + 1};
        events.push_back(std::move(event));
    }
}

}  // namespace

RhythmReport assemble_rhythm(const StaffContext& staff, const std::vector<HeadCandidate>& heads,
                             const std::vector<RestCandidate>& rests,
                             const std::vector<StemCandidate>& stems,
                             const std::vector<BeamSegment>& beams,
                             const std::vector<DotCandidate>& dots,
                             const std::vector<TieCandidate>& ties,
                             std::vector<Evidence> slur_evidence, bool multi_voice, bool grace) {
    RhythmReport report;
    report.bar_ticks = staff.bar_ticks;

    std::vector<RawEvent> events;
    std::vector<int> head_event(heads.size(), -1);
    bool flag_unknown = false;
    bool unattached_head = false;
    append_stem_events(heads, stems, staff, flag_unknown, events, head_event);
    append_whole_events(heads, staff, unattached_head, events, head_event);
    append_clipped_head_events(stems, staff, flag_unknown, events);

    std::vector<int> rest_event(rests.size(), -1);
    for (int rest_index = 0; rest_index < static_cast<int>(rests.size()); ++rest_index) {
        const RestCandidate& rest = rests[static_cast<std::size_t>(rest_index)];
        RawEvent event;
        event.x_center = rect_center_x_px(rest.box);
        event.rest = true;
        event.head_box = rest.box;
        event.duration_ticks =
            rest_duration_ticks(rest.kind, staff.ticks_per_beat, staff.bar_ticks);
        event.confidence = rest.confidence;
        rest_event[static_cast<std::size_t>(rest_index)] = static_cast<int>(events.size());
        events.push_back(std::move(event));
    }

    // 附点：一个锚点最多 1 个点；同一锚点 >=2 个点 = 双附点（不支持）。
    bool double_dot = false;
    std::vector<int> dots_per_head(heads.size(), 0);
    std::vector<int> dots_per_rest(rests.size(), 0);
    for (const DotCandidate& dot : dots) {
        if (dot.anchor_head >= 0) {
            ++dots_per_head[static_cast<std::size_t>(dot.anchor_head)];
            const int event_index = head_event[static_cast<std::size_t>(dot.anchor_head)];
            if (event_index >= 0) {
                events[static_cast<std::size_t>(event_index)].dotted = true;
                events[static_cast<std::size_t>(event_index)].dot_box = dot.box;
            }
        } else if (dot.anchor_rest >= 0) {
            ++dots_per_rest[static_cast<std::size_t>(dot.anchor_rest)];
            const int event_index = rest_event[static_cast<std::size_t>(dot.anchor_rest)];
            if (event_index >= 0) {
                events[static_cast<std::size_t>(event_index)].dotted = true;
                events[static_cast<std::size_t>(event_index)].dot_box = dot.box;
            }
        }
    }
    for (const int count : dots_per_head) {
        double_dot = double_dot || count > 1;
    }
    for (const int count : dots_per_rest) {
        double_dot = double_dot || count > 1;
    }
    for (RawEvent& event : events) {
        if (event.dotted && event.duration_ticks > 0) {
            event.duration_ticks =
                event.duration_ticks * rt::kDottedRatioNum / rt::kDottedRatioDen;
        }
    }

    // 连音弧：tie 候选映射到事件；slur 只记 evidence。
    std::vector<Evidence> extra_evidence = std::move(slur_evidence);
    for (const TieCandidate& tie : ties) {
        const int event_a = head_event[static_cast<std::size_t>(tie.first_head)];
        const int event_b = head_event[static_cast<std::size_t>(tie.second_head)];
        if (event_a < 0 || event_b < 0 || event_a == event_b) {
            continue;
        }
        const int first = std::min(event_a, event_b);
        const int second = std::max(event_a, event_b);
        events[static_cast<std::size_t>(first)].tie_out = true;
        events[static_cast<std::size_t>(second)].tie_in = true;
        const Rect& box_a = heads[static_cast<std::size_t>(tie.first_head)].box;
        const Rect& box_b = heads[static_cast<std::size_t>(tie.second_head)].box;
        extra_evidence.push_back(Evidence{
            "tie",
            Rect{std::min(box_a.x, box_b.x), std::min(box_a.y, box_b.y),
                 std::max(box_a.x1(), box_b.x1()) - std::min(box_a.x, box_b.x),
                 std::max(box_a.y1(), box_b.y1()) - std::min(box_a.y, box_b.y)},
            0.55});
    }

    bool unknown_rest = false;
    for (const RestCandidate& rest : rests) {
        unknown_rest = unknown_rest || rest.kind == RestKind::kUnknown;
    }

    // 判状态（不硬读：判不准整格 abstain，明确不支持整格 unsupported）。
    const auto finish = [&](RhythmStatus status, std::string reason) {
        report.status = status;
        report.reason = std::move(reason);
        report.duration_ticks_sum = 0;
        report.events.clear();
        return report;
    };
    if (multi_voice) {
        return finish(RhythmStatus::kUnsupported, "multi_voice_unsupported");
    }
    if (grace) {
        return finish(RhythmStatus::kUnsupported, "grace_unsupported");
    }
    if (double_dot) {
        return finish(RhythmStatus::kUnsupported, "double_dot_unsupported");
    }
    if (unknown_rest) {
        return finish(RhythmStatus::kAbstain, "rest_unknown");
    }
    if (flag_unknown) {
        return finish(RhythmStatus::kAbstain, "flag_unknown");
    }
    if (unattached_head) {
        return finish(RhythmStatus::kAbstain, "head_without_stem");
    }
    for (const RawEvent& event : events) {
        if (event.duration_ticks <= 0) {
            return finish(RhythmStatus::kAbstain, "duration_unknown");
        }
    }
    if (events.empty()) {
        return finish(RhythmStatus::kAbstain, "no_rhythm_events");
    }
    // 三连音没有可机械判读的记号（旧版也没做过）：整小节时值合计恰好是 3/2 倍小节长度时，
    // 最可能是三连音被按普通时值读出来 -> 明确不支持，不硬读。
    int sum = 0;
    for (const RawEvent& event : events) {
        sum += event.duration_ticks;
    }
    if (staff.bar_ticks > 0 && sum * 2 == staff.bar_ticks * 3) {
        return finish(RhythmStatus::kUnsupported, "tuplet_unsupported");
    }
    report.duration_ticks_sum = sum;

    // 输出：按 x 排序后按时值累加 onset。
    std::stable_sort(events.begin(), events.end(), [](const RawEvent& left, const RawEvent& right) {
        return left.x_center < right.x_center;
    });
    int onset = 0;
    for (const RawEvent& event : events) {
        RhythmEvent out;
        out.x_center = event.x_center;
        out.onset_tick = onset;
        onset += event.duration_ticks;
        out.duration_ticks = event.duration_ticks;
        out.flags = event.flags;
        out.beamed = event.beamed;
        out.rest = event.rest;
        out.dotted = event.dotted;
        out.head_clipped = event.head_clipped;
        out.confidence = std::min(1.0, std::max(0.0, event.confidence));
        out.head_box = event.head_box;
        out.head_boxes = event.head_boxes;
        out.stem_box = event.stem_box;
        out.flag_box = event.flag_box;
        out.dot_box = event.dot_box;
        out.tie_in = event.tie_in;
        out.tie_out = event.tie_out;
        report.events.push_back(std::move(out));
    }
    append_evidence(report, heads, rests, stems, beams, dots, std::move(extra_evidence));
    return report;
}

}  // namespace detail

}  // namespace aiaomr::measure
