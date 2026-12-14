// P0-16：窄首格被 clip_header 丢掉后，按旧 box 索引算出的 marks/printed/拍号事件要同步到
// 新索引；非窄首格（不丢格）时保持原样。纯 boxes/struct 测试，不生成合成页。
#include "catch_amalgamated.hpp"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "../../internal/printed.hpp"
#include "../../internal/structure_marks.hpp"
#include "../../internal/system_detect.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

// 内部入口定义在 api/system_plan.cpp；内部头未声明，测试按签名前向声明。
namespace aiaomr::skeleton::detail {
bool align_results_after_first_box_drop(std::size_t boxes_before_cut,
                                        const std::vector<common::Rect>& boxes_after_cut,
                                        StructureMarks& marks, PrintedChain& printed,
                                        std::vector<TimeSigEvent>& time_events, int first_measure);
}

namespace {

detail::BoxPrinted printed_box(int value) {
    detail::BoxPrinted box;
    box.printed = value;
    return box;
}

skeleton::TimeSigEvent time_event(int measure, skeleton::TimeSigSource source) {
    skeleton::TimeSigEvent event;
    event.measure = measure;
    event.source = source;
    return event;
}

} // namespace

TEST_CASE("skeleton header cut: 窄首格被丢弃并把后续格前移", "[skeleton][header-cut]") {
    std::vector<common::Rect> boxes = {common::Rect{100, 0, 300, 100},
                                       common::Rect{300, 0, 900, 100}};
    REQUIRE(detail::clip_header(boxes, 250));
    REQUIRE(boxes.size() == 1);
    CHECK(boxes.front().x == 300);
    CHECK(boxes.front().width == 900);

    // 不满足窄首格时只收窄首格，不丢格（索引不变）。
    std::vector<common::Rect> wide = {common::Rect{100, 0, 300, 100},
                                      common::Rect{420, 0, 480, 100}};
    REQUIRE(detail::clip_header(wide, 120));
    REQUIRE(wide.size() == 2);
    CHECK(wide.front().x == 120);
    CHECK(wide.front().x1() == 400);
}

TEST_CASE("skeleton header cut: 丢格后 marks/printed/拍号事件按新索引落表",
          "[skeleton][header-cut]") {
    // 旧 boxes 4 格（box0 是 header 残格），丢格后新 boxes 3 格（first_measure=26）。
    detail::StructureMarks marks;
    marks.barlines = {
        {0, skeleton::BarlineKind::kSingle, false},     // 旧首格右缘 = 新首格左缘：丢
        {1, skeleton::BarlineKind::kRepeatStart, true}, // 新 box0 左缘
        {2, skeleton::BarlineKind::kRepeatEnd, false},  // 旧 box2 右缘 -> 新 box1 右缘
        {3, skeleton::BarlineKind::kFinal, false},      // 旧 box3 右缘 -> 新 box2 右缘
    };
    marks.repeats = {{0, 3}, {1, 2}};
    marks.endings = {{0, 1, 2}, {1, 2, 1}};
    marks.navigations = {{1, skeleton::NavigationKind::kSegno}};
    detail::PrintedChain printed;
    printed.boxes = {printed_box(0), printed_box(27), printed_box(28), printed_box(0)};
    std::vector<skeleton::TimeSigEvent> events = {
        time_event(26, skeleton::TimeSigSource::kChange),   // 旧 box0 头窗
        time_event(27, skeleton::TimeSigSource::kChange),   // 旧 box1
        time_event(28, skeleton::TimeSigSource::kChange),   // 旧 box2
        time_event(29, skeleton::TimeSigSource::kChange),   // 旧 box3
        time_event(30, skeleton::TimeSigSource::kCourtesy), // 系统末 courtesy
    };
    const std::vector<common::Rect> boxes_after = {
        common::Rect{174, 0, 1556, 100},
        common::Rect{1556, 0, 3077, 100},
        common::Rect{3077, 0, 3799, 100},
    };
    REQUIRE(detail::align_results_after_first_box_drop(/*boxes_before_cut=*/4, boxes_after, marks,
                                                       printed, events, /*first_measure=*/26));

    REQUIRE(marks.barlines.size() == 3);
    CHECK(marks.barlines[0].box == 0);
    CHECK(marks.barlines[0].kind == skeleton::BarlineKind::kRepeatStart);
    CHECK(marks.barlines[0].left_edge);
    CHECK(marks.barlines[1].box == 1);
    CHECK(marks.barlines[1].kind == skeleton::BarlineKind::kRepeatEnd);
    CHECK(marks.barlines[2].box == 2);
    CHECK(marks.barlines[2].kind == skeleton::BarlineKind::kFinal);
    REQUIRE(marks.repeats.size() == 1);
    CHECK(marks.repeats[0].box == 0);
    CHECK(marks.repeats[0].times == 2);
    REQUIRE(marks.endings.size() == 1);
    CHECK(marks.endings[0].from_box == 0);
    CHECK(marks.endings[0].to_box == 1);
    CHECK(marks.endings[0].pass == 1);
    REQUIRE(marks.navigations.size() == 1);
    CHECK(marks.navigations[0].box == 0);

    REQUIRE(printed.boxes.size() == 3);
    CHECK(printed.boxes[0].printed == 27);
    CHECK(printed.boxes[1].printed == 28);
    CHECK(printed.boxes[2].printed == 0);

    REQUIRE(events.size() == 5);
    CHECK(events[0].measure == 26); // 旧 box0 头窗仍属新首格（6/8 首格）
    CHECK(events[1].measure == 26);
    CHECK(events[2].measure == 27);
    CHECK(events[3].measure == 28);
    CHECK(events[4].measure == 29); // courtesy：26 + 新 3 格

    // 映射到全曲编号：记号落在正确小节，不再整体错位/丢尾部。
    skeleton::SkeletonResult result;
    detail::map_system_marks(result, marks, {26, 27, 28});
    REQUIRE(result.meta.barlines.size() == 3);
    CHECK(result.meta.barlines[0].measure == 26);
    CHECK(result.meta.barlines[0].side == skeleton::BarlineSide::kStart);
    CHECK(result.meta.barlines[0].kind == skeleton::BarlineKind::kRepeatStart);
    CHECK(result.meta.barlines[1].measure == 27);
    CHECK(result.meta.barlines[1].side == skeleton::BarlineSide::kEnd);
    CHECK(result.meta.barlines[1].kind == skeleton::BarlineKind::kRepeatEnd);
    CHECK(result.meta.barlines[2].measure == 28);
    CHECK(result.meta.barlines[2].side == skeleton::BarlineSide::kEnd);
    CHECK(result.meta.barlines[2].kind == skeleton::BarlineKind::kFinal);
    REQUIRE(result.meta.repeat_counts.size() == 1);
    CHECK(result.meta.repeat_counts[0].measure == 26);
    CHECK(result.meta.repeat_counts[0].times == 2);
    REQUIRE(result.meta.endings.size() == 1);
    CHECK(result.meta.endings[0].from_measure == 26);
    CHECK(result.meta.endings[0].to_measure == 27);
    CHECK(result.meta.endings[0].pass == 1);
    REQUIRE(result.meta.navigations.size() == 1);
    CHECK(result.meta.navigations[0].measure == 26);
}

TEST_CASE("skeleton header cut: 未丢格（非窄首格）时结果原样不动", "[skeleton][header-cut]") {
    detail::StructureMarks marks;
    marks.barlines = {{0, skeleton::BarlineKind::kSingle, false},
                      {1, skeleton::BarlineKind::kFinal, false}};
    marks.repeats = {{1, 2}};
    marks.endings = {{0, 1, 1}};
    detail::PrintedChain printed;
    printed.boxes = {printed_box(24), printed_box(25)};
    std::vector<skeleton::TimeSigEvent> events = {
        time_event(24, skeleton::TimeSigSource::kChange),
        time_event(26, skeleton::TimeSigSource::kCourtesy),
    };
    const std::vector<common::Rect> boxes = {common::Rect{100, 0, 500, 100},
                                             common::Rect{500, 0, 900, 100}};
    CHECK_FALSE(detail::align_results_after_first_box_drop(/*boxes_before_cut=*/2, boxes, marks,
                                                           printed, events, /*first_measure=*/24));
    REQUIRE(marks.barlines.size() == 2);
    CHECK(marks.barlines[0].box == 0);
    CHECK(marks.barlines[1].box == 1);
    REQUIRE(marks.repeats.size() == 1);
    CHECK(marks.repeats[0].box == 1);
    REQUIRE(marks.endings.size() == 1);
    CHECK(marks.endings[0].from_box == 0);
    CHECK(marks.endings[0].to_box == 1);
    REQUIRE(printed.boxes.size() == 2);
    CHECK(printed.boxes[0].printed == 24);
    CHECK(printed.boxes[1].printed == 25);
    REQUIRE(events.size() == 2);
    CHECK(events[0].measure == 24);
    CHECK(events[1].measure == 26);
}

TEST_CASE("skeleton header cut: 首格弱锚定把首小节号读进旧 box0 时带回新首格",
          "[skeleton][header-cut]") {
    // 首小节号印在 header 右缘：首格弱锚定可能把它读进旧 box0（header 残格）。
    // 丢格后新首格没有号时，应把旧 box0 的号带到新首格，不能随残格丢掉。
    detail::StructureMarks marks;
    detail::PrintedChain printed;
    printed.boxes = {printed_box(26), printed_box(0), printed_box(27), printed_box(0)};
    std::vector<skeleton::TimeSigEvent> events;
    const std::vector<common::Rect> boxes_after = {common::Rect{174, 0, 1000, 100},
                                                   common::Rect{1000, 0, 2000, 100},
                                                   common::Rect{2000, 0, 3000, 100}};
    REQUIRE(detail::align_results_after_first_box_drop(4, boxes_after, marks, printed, events, 26));
    REQUIRE(printed.boxes.size() == 3);
    CHECK(printed.boxes[0].printed == 26);
    CHECK(printed.boxes[1].printed == 27);
    CHECK(printed.boxes[2].printed == 0);

    // 新首格已有锚定号（旧 box1）时不覆盖，旧 box0 的号随残格丢弃。
    detail::StructureMarks marks_dup;
    detail::PrintedChain both;
    both.boxes = {printed_box(99), printed_box(26), printed_box(27)};
    const std::vector<common::Rect> boxes_two = {common::Rect{174, 0, 1000, 100},
                                                 common::Rect{1000, 0, 2000, 100}};
    REQUIRE(detail::align_results_after_first_box_drop(3, boxes_two, marks_dup, both, events, 26));
    REQUIRE(both.boxes.size() == 2);
    CHECK(both.boxes[0].printed == 26);
    CHECK(both.boxes[1].printed == 27);
}
