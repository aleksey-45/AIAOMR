#include "rhythm_internal.hpp"

#include <cstddef>
#include <vector>

#include "aiaomr/measure/api.hpp"

// staff 事件上的连音记号标注（slur 区间 / pair slide 起点），在事件按 x 排序之后调用：
// 事件下标即时间顺序；head 下标经 event_of_head 映射到事件。
namespace aiaomr::writers::detail {

// slur 弧按 head 起止；GP5 用 hammer/legato 位从起点连续标到终点前一个事件
// （读到第一个没有该位的 event 才闭合 slur，见 importgtp-gp5 createSlur）。
void annotate_slurs(const std::vector<measure::NoteHead>& noteheads,
                    const std::vector<measure::ConnectorMark>& connectors,
                    std::vector<RhythmEvent>& events) {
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
        for (int event_index = from_event; event_index < to_event; ++event_index) {
            events[static_cast<std::size_t>(event_index)].slur = true;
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

} // namespace aiaomr::writers::detail
