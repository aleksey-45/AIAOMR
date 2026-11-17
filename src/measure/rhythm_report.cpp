// M3c 报告：几何证据整理 + 状态/事件序列化。装配在 rhythm_assemble.cpp。
#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure {
namespace detail {
namespace {

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

}  // namespace

void append_evidence(RhythmReport& report, const std::vector<HeadCandidate>& heads,
                     const std::vector<RestCandidate>& rests,
                     const std::vector<StemCandidate>& stems,
                     const std::vector<BeamSegment>& beams,
                     const std::vector<DotCandidate>& dots, std::vector<Evidence> extra) {
    for (const HeadCandidate& head : heads) {
        report.evidence.push_back(Evidence{"head", head.box, head.confidence});
    }
    for (const StemCandidate& stem : stems) {
        report.evidence.push_back(Evidence{
            "stem",
            common::Rect{round_to_int(stem.x) - 1, stem.raw_top, 3,
                         stem.raw_bottom - stem.raw_top + 1},
            0.85});
        if (stem.flag_hooks > 0) {
            report.evidence.push_back(Evidence{"flag", stem.flag_box, stem.flag_confidence});
        }
    }
    for (const BeamSegment& beam : beams) {
        report.evidence.push_back(Evidence{"beam", beam.box, 0.85});
    }
    for (const RestCandidate& rest : rests) {
        report.evidence.push_back(Evidence{"rest", rest.box, rest.confidence});
    }
    for (const DotCandidate& dot : dots) {
        report.evidence.push_back(Evidence{"dot", dot.box, 0.75});
    }
    report.evidence.insert(report.evidence.end(), extra.begin(), extra.end());
    std::stable_sort(report.evidence.begin(), report.evidence.end(),
                     [](const Evidence& left, const Evidence& right) {
                         if (left.box.x != right.box.x) {
                             return left.box.x < right.box.x;
                         }
                         if (left.box.y != right.box.y) {
                             return left.box.y < right.box.y;
                         }
                         return left.kind < right.kind;
                     });
}

}  // namespace detail

common::Json to_json(const RhythmEvent& event) {
    common::Json json;
    json["x_center"] = event.x_center;
    json["onset_tick"] = event.onset_tick;
    json["duration_ticks"] = event.duration_ticks;
    json["flags"] = event.flags;
    json["beamed"] = event.beamed;
    json["rest"] = event.rest;
    json["dotted"] = event.dotted;
    json["tie_in"] = event.tie_in;
    json["tie_out"] = event.tie_out;
    json["head_clipped"] = event.head_clipped;
    json["confidence"] = event.confidence;
    json["head_box"] = detail::rect_json(event.head_box);
    common::Json head_boxes = common::Json::array();
    for (const common::Rect& box : event.head_boxes) {
        head_boxes.push_back(detail::rect_json(box));
    }
    json["head_boxes"] = std::move(head_boxes);
    json["stem_box"] = detail::rect_json(event.stem_box);
    json["flag_box"] = detail::rect_json(event.flag_box);
    json["dot_box"] = detail::rect_json(event.dot_box);
    return json;
}

common::Json to_json(const RhythmReport& report) {
    common::Json json;
    const char* status = "ok";
    if (report.status == RhythmStatus::kAbstain) {
        status = "abstain";
    } else if (report.status == RhythmStatus::kUnsupported) {
        status = "unsupported";
    }
    json["status"] = status;
    json["reason"] = report.reason;
    json["bar_ticks"] = report.bar_ticks;
    json["duration_ticks_sum"] = report.duration_ticks_sum;
    common::Json events = common::Json::array();
    for (const RhythmEvent& event : report.events) {
        events.push_back(to_json(event));
    }
    json["events"] = std::move(events);
    common::Json evidence = common::Json::array();
    for (const Evidence& item : report.evidence) {
        evidence.push_back(common::Json{{"kind", item.kind},
                                        {"box", detail::rect_json(item.box)},
                                        {"confidence", item.confidence}});
    }
    json["evidence"] = std::move(evidence);
    return json;
}

}  // namespace aiaomr::measure
