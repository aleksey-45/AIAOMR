#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"

using aiaomr::common::Rect;

TEST_CASE("Rect basic geometry", "[common][rect]") {
    const Rect rect{10, 20, 30, 40};
    REQUIRE(rect.x1() == 40);
    REQUIRE(rect.y1() == 60);
    REQUIRE(rect.area() == 1200);
    REQUIRE(rect.contains(10, 20));
    REQUIRE(rect.contains(39, 59));
    REQUIRE_FALSE(rect.contains(40, 60));
}

TEST_CASE("Rect intersect and unite", "[common][rect]") {
    const Rect a{0, 0, 10, 10};
    const Rect b{5, 5, 10, 10};
    const Rect overlapping = aiaomr::common::intersect(a, b);
    REQUIRE(overlapping.x == 5);
    REQUIRE(overlapping.y == 5);
    REQUIRE(overlapping.width == 5);
    REQUIRE(overlapping.height == 5);

    const Rect touching = aiaomr::common::intersect(a, Rect{10, 0, 5, 5});
    REQUIRE(touching.empty());

    const Rect united = aiaomr::common::unite(a, b);
    REQUIRE(united.x == 0);
    REQUIRE(united.y == 0);
    REQUIRE(united.width == 15);
    REQUIRE(united.height == 15);
}

TEST_CASE("Rect expand clamps to image bounds", "[common][rect]") {
    const Rect expanded = aiaomr::common::expand(Rect{1, 1, 8, 8}, 5, 10, 10);
    REQUIRE(expanded.x == 0);
    REQUIRE(expanded.y == 0);
    REQUIRE(expanded.x1() == 10);
    REQUIRE(expanded.y1() == 10);

    const Rect clamped = aiaomr::common::clamp(Rect{-4, -4, 10, 10}, 20, 20);
    REQUIRE(clamped.x == 0);
    REQUIRE(clamped.y == 0);
    REQUIRE(clamped.x1() == 6);
    REQUIRE(clamped.y1() == 6);
}
