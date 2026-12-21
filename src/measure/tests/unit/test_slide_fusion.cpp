// staff slide × connector 融合：纯几何/下标单测（不读像素）。
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../staff/marks/slide_scan.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail::staff;

namespace {

measure::NoteHead make_head(float cx, float cy) {
    measure::NoteHead head;
    head.cx = cx;
    head.cy = cy;
    head.box = common::Rect{static_cast<int>(cx) - 10, static_cast<int>(cy) - 8, 20, 16};
    head.line_index = 2;
    head.space_index = -1;
    head.position = measure::NoteHeadPosition::kOnLine;
    head.fill = measure::NoteHeadFill::kFilled;
    return head;
}

measure::StaffSlide make_slide(int from, int to, common::Rect box,
                               std::vector<common::PointF> points) {
    measure::StaffSlide slide;
    slide.from_head = from;
    slide.to_head = to;
    slide.box = box;
    slide.points = std::move(points);
    return slide;
}

measure::ConnectorMark make_arc(const std::string& kind, int from, int to, common::Rect box,
                                std::vector<common::PointF> points) {
    measure::ConnectorMark arc;
    arc.kind = kind;
    arc.from_head = from;
    arc.to_head = to;
    arc.box = box;
    arc.points = std::move(points);
    return arc;
}

// 一条远在下方/上方、与滑线不同墨迹的弧（points 为平滑折线）。
measure::ConnectorMark slur_below(int from, int to, float x0, float x1, float y) {
    std::vector<common::PointF> points;
    for (int step = 0; step <= 8; ++step) {
        const float t = static_cast<float>(step) / 8.0f;
        points.push_back(common::PointF{x0 + (x1 - x0) * t, y + 12.0f * std::sin(3.14159f * t)});
    }
    return make_arc(
        "slur", from, to,
        common::Rect{static_cast<int>(x0), static_cast<int>(y), static_cast<int>(x1 - x0), 16},
        std::move(points));
}

bool has_warning(const std::vector<common::Warning>& warnings, const std::string& code) {
    for (const common::Warning& warning : warnings) {
        if (warning.code == code) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("fusion: 同端点 slide+slur 弧 → 一个 legato_slide 且弧移出 connectors",
          "[measure][staff][slide][fusion]") {
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 100.0f),
                                                  make_head(120.0f, 100.0f)};
    std::vector<measure::StaffSlide> slides = {
        make_slide(0, 1, common::Rect{55, 80, 40, 30},
                   {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}})};
    std::vector<measure::ConnectorMark> connectors = {slur_below(0, 1, 50.0f, 110.0f, 140.0f)};
    std::vector<measure::StaffSlidePair> pairs;
    std::vector<common::Warning> warnings;

    detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);

    REQUIRE(pairs.size() == 1);
    CHECK(pairs[0].kind == measure::StaffSlidePairKind::kLegatoSlide);
    CHECK(pairs[0].from_head == 0);
    CHECK(pairs[0].to_head == 1);
    CHECK(pairs[0].arc_box.has_value());
    CHECK(pairs[0].arc_points.size() == 9);
    CHECK(connectors.empty()); // 融合消费的弧不再进 connectors
    CHECK(slides.size() == 1); // 原始 slides 保留
}

TEST_CASE("fusion: 有 slide 无弧 → shift_slide；只有弧 → 独立 slur",
          "[measure][staff][slide][fusion]") {
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 100.0f),
                                                  make_head(120.0f, 100.0f)};
    SECTION("slide only") {
        std::vector<measure::StaffSlide> slides = {
            make_slide(0, 1, common::Rect{55, 80, 40, 30},
                       {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}})};
        std::vector<measure::ConnectorMark> connectors;
        std::vector<measure::StaffSlidePair> pairs;
        std::vector<common::Warning> warnings;
        detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);
        REQUIRE(pairs.size() == 1);
        CHECK(pairs[0].kind == measure::StaffSlidePairKind::kShiftSlide);
        CHECK_FALSE(pairs[0].arc_box.has_value());
        CHECK(connectors.empty());
    }
    SECTION("arc only") {
        std::vector<measure::StaffSlide> slides;
        std::vector<measure::ConnectorMark> connectors = {slur_below(0, 1, 50.0f, 110.0f, 140.0f)};
        std::vector<measure::StaffSlidePair> pairs;
        std::vector<common::Warning> warnings;
        detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);
        CHECK(pairs.empty());
        REQUIRE(connectors.size() == 1);
        CHECK(connectors[0].kind == "slur");
    }
}

TEST_CASE("fusion: 一条弧覆盖连续 slide 链 → 每条都 legato、弧只消费一次",
          "[measure][staff][slide][fusion]") {
    const std::vector<measure::NoteHead> heads = {
        make_head(40.0f, 100.0f), make_head(120.0f, 100.0f), make_head(200.0f, 100.0f)};
    std::vector<measure::StaffSlide> slides = {
        make_slide(0, 1, common::Rect{55, 80, 40, 30},
                   {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}}),
        make_slide(1, 2, common::Rect{135, 80, 40, 30},
                   {common::PointF{135.0f, 110.0f}, common::PointF{175.0f, 80.0f}})};
    std::vector<measure::ConnectorMark> connectors = {slur_below(0, 2, 50.0f, 190.0f, 150.0f)};
    std::vector<measure::StaffSlidePair> pairs;
    std::vector<common::Warning> warnings;

    detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);

    REQUIRE(pairs.size() == 2);
    CHECK(pairs[0].kind == measure::StaffSlidePairKind::kLegatoSlide);
    CHECK(pairs[0].from_head == 0);
    CHECK(pairs[0].to_head == 1);
    CHECK(pairs[1].kind == measure::StaffSlidePairKind::kLegatoSlide);
    CHECK(pairs[1].from_head == 1);
    CHECK(pairs[1].to_head == 2);
    CHECK(connectors.empty());
}

TEST_CASE("fusion: 跨多音 slur 中间缺一条 slide → 弧仍是独立 slur，slide 不升级",
          "[measure][staff][slide][fusion]") {
    const std::vector<measure::NoteHead> heads = {
        make_head(40.0f, 100.0f), make_head(120.0f, 100.0f), make_head(200.0f, 100.0f)};
    std::vector<measure::StaffSlide> slides = {
        make_slide(0, 1, common::Rect{55, 80, 40, 30},
                   {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}})};
    std::vector<measure::ConnectorMark> connectors = {slur_below(0, 2, 50.0f, 190.0f, 150.0f)};
    std::vector<measure::StaffSlidePair> pairs;
    std::vector<common::Warning> warnings;

    detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);

    REQUIRE(pairs.size() == 1);
    CHECK(pairs[0].kind == measure::StaffSlidePairKind::kShiftSlide);
    REQUIRE(connectors.size() == 1);
    CHECK(connectors[0].kind == "slur");
    CHECK(connectors[0].to_head == 2);
}

TEST_CASE("fusion: tie 优先（不融合、清 slide pair）；slide 落在弧墨迹上不融合",
          "[measure][staff][slide][fusion]") {
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 100.0f),
                                                  make_head(120.0f, 100.0f)};
    SECTION("tie + slide") {
        std::vector<measure::StaffSlide> slides = {
            make_slide(0, 1, common::Rect{55, 80, 40, 30},
                       {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}})};
        std::vector<measure::ConnectorMark> connectors = {slur_below(0, 1, 50.0f, 110.0f, 140.0f)};
        connectors[0].kind = "tie";
        std::vector<measure::StaffSlidePair> pairs;
        std::vector<common::Warning> warnings;
        detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);
        CHECK(pairs.empty());
        REQUIRE(connectors.size() == 1);
        CHECK(connectors[0].kind == "tie");
    }
    SECTION("slide 与弧同墨") {
        const common::Rect shared{55, 80, 40, 30};
        std::vector<measure::StaffSlide> slides = {make_slide(
            0, 1, shared, {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}})};
        std::vector<measure::ConnectorMark> connectors = {make_arc(
            "slur", 0, 1, shared, {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}})};
        std::vector<measure::StaffSlidePair> pairs;
        std::vector<common::Warning> warnings;
        detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);
        CHECK(pairs.empty());
        CHECK(has_warning(warnings, "slide_on_arc_ink"));
        REQUIRE(connectors.size() == 1);
        CHECK(connectors[0].kind == "slur");
    }
}

TEST_CASE("fusion: 单侧 slide 不进 pair；重合同 pair 去重/异墨歧义不输出",
          "[measure][staff][slide][fusion]") {
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 100.0f),
                                                  make_head(120.0f, 100.0f)};
    SECTION("single sided") {
        std::vector<measure::StaffSlide> slides = {
            make_slide(-1, 1, common::Rect{55, 80, 40, 30},
                       {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}})};
        std::vector<measure::ConnectorMark> connectors;
        std::vector<measure::StaffSlidePair> pairs;
        std::vector<common::Warning> warnings;
        detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);
        CHECK(pairs.empty());
        CHECK(slides.size() == 1);
    }
    SECTION("same ink duplicate → keep one + warning") {
        const common::Rect box{55, 80, 40, 30};
        const std::vector<common::PointF> points{common::PointF{55.0f, 110.0f},
                                                 common::PointF{95.0f, 80.0f}};
        std::vector<measure::StaffSlide> slides = {make_slide(0, 1, box, points),
                                                   make_slide(0, 1, box, points)};
        std::vector<measure::ConnectorMark> connectors;
        std::vector<measure::StaffSlidePair> pairs;
        std::vector<common::Warning> warnings;
        detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);
        REQUIRE(pairs.size() == 1);
        CHECK(pairs[0].kind == measure::StaffSlidePairKind::kShiftSlide);
        CHECK(has_warning(warnings, "slide_pair_duplicate"));
    }
    SECTION("different ink duplicate → ambiguous, no pair") {
        std::vector<measure::StaffSlide> slides = {
            make_slide(0, 1, common::Rect{55, 80, 40, 30},
                       {common::PointF{55.0f, 110.0f}, common::PointF{95.0f, 80.0f}}),
            make_slide(0, 1, common::Rect{70, 60, 40, 30},
                       {common::PointF{70.0f, 90.0f}, common::PointF{110.0f, 60.0f}})};
        std::vector<measure::ConnectorMark> connectors;
        std::vector<measure::StaffSlidePair> pairs;
        std::vector<common::Warning> warnings;
        detail::fuse_staff_slide_pairs(slides, heads, 20.0, connectors, pairs, warnings);
        CHECK(pairs.empty());
        CHECK(has_warning(warnings, "slide_pair_ambiguous"));
        CHECK(slides.size() == 2);
    }
}
