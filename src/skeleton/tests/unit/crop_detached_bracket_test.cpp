// task-6：Dancing Line 钢琴下方踏板/8va 横括线被 crop 下界切掉。括线的竖 tick 稀疏（每行
// 3–5 个暗像素，低于 min_ink=(x1-x0)/80），横线又在 tick 顶下方 ~36px；当 staff 墨迹离横线
// >kGapRows=1deg 时 expand_box_to_ink 提前 break，box 到不了括线（page1 实测：M6 box y1=1898
// vs 横线 1937..1939；M12 2609 vs 2648..2650；M15 2601 vs 2648..2650；M28 4732 vs 4788）。
// 修法：gap 超 1deg 后仍扫到现有 neighbor hard limit，只接受连续长横 run（括线横线；page1 实测
// 占格宽 71%–94%，取格宽 50% 为下界）。本测试只锁几何可达性，不锁样本坐标。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../internal/system_detect.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace test_support = aiaomr::skeleton::test_support;

namespace {

constexpr int kPageW = 900;
constexpr int kPageH = 620;
constexpr double kCut = 128.0;
constexpr float kDeg = 30.0f;

void draw_horizontal(detail::Gray& gray, int y0, int y1, int x0, int x1) {
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            test_support::plot(gray, x, y, 0);
        }
    }
}

// 初始 content=100..800 x 100..400；上方 staff/beam 墨迹止于 y372；tick 在 422..459 每行仅
// 6 个暗像素（< min_ink=8）；横括线在 460..462。长括线 x=120..780（660px=94% 格宽），
// 短孤立横线 x=430..590（160px=23% 格宽）。
detail::Gray make_bracket_page(bool long_bracket) {
    detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
    draw_horizontal(gray, 355, 372, 250, 420);
    for (const int x : {240, 650}) {
        draw_horizontal(gray, 422, 459, x, x + 3);
    }
    if (long_bracket) {
        draw_horizontal(gray, 460, 462, 120, 780);
    } else {
        draw_horizontal(gray, 460, 462, 430, 590);
    }
    return gray;
}

common::Rect initial_box() {
    return common::Rect{100, 100, 700, 300};
}

} // namespace

TEST_CASE("crop: detached bottom bracket horizontal line is included past 1deg gap",
          "[skeleton][crop]") {
    const detail::Gray gray = make_bracket_page(true);
    const common::Rect box = initial_box();
    const common::Rect expanded =
        detail::expand_box_to_ink(gray, box, 12.0, kDeg, kPageH, kCut, 0, 560);
    CHECK(expanded.x == box.x);
    CHECK(expanded.x1() == box.x1());
    // 横括线 460..462 必须进入扩后 box（旧实现停在 402）。
    CHECK(expanded.y1() >= 463);
}

TEST_CASE("crop: short isolated mark far below staff is not swallowed by gap bridge",
          "[skeleton][crop]") {
    const detail::Gray gray = make_bracket_page(false);
    const common::Rect expanded =
        detail::expand_box_to_ink(gray, initial_box(), 12.0, kDeg, kPageH, kCut, 0, 560);
    // 160px < 50% 格宽：不是括线长横线，不跨 gap 接收；tick 行仍低于 min_ink。
    CHECK(expanded.y1() < 422);
    CHECK(expanded.y1() == 402);
}

TEST_CASE("crop: detached long line beyond neighbor hard limit is not swallowed",
          "[skeleton][crop]") {
    detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
    draw_horizontal(gray, 355, 372, 250, 420);
    // 下一系统边界 y_max=540 → bottom_limit=540-0.5deg(15)=525；长横线在 530..532 之外。
    draw_horizontal(gray, 530, 532, 120, 780);
    const common::Rect expanded =
        detail::expand_box_to_ink(gray, initial_box(), 12.0, kDeg, kPageH, kCut, 0, 540);
    CHECK(expanded.y1() == 402);
    CHECK(expanded.y1() < 530);
}

TEST_CASE("crop: previous-system bracket above box is not swallowed", "[skeleton][crop]") {
    detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
    // 当前 content y=300..400，墨迹 355..372（在 box 内）；上一系统横括线挂在系统间 gap 的
    // y=200..202，距 box 顶 >1deg。只向下放宽括线可达性，不能向上把它吸进来。
    draw_horizontal(gray, 355, 372, 250, 420);
    draw_horizontal(gray, 200, 202, 120, 780);
    const common::Rect expanded = detail::expand_box_to_ink(gray, common::Rect{100, 300, 700, 100},
                                                            12.0, kDeg, kPageH, kCut, 0, 560);
    CHECK(expanded.y == 298);
    CHECK(expanded.y > 202);
}

// T36：分离长横线门 = 内容格宽 × kDetachedLineMinRunRatio(0.5)，整数 floor 语义。宽 700：
// 349px 拒（0.4986）、350px 收（0.500）；奇数宽 701：350px（0.4993）仍收。0.5 由实测正负
// 分布分离支撑（正例 0.573–0.932、非括线 max 0.385），不是纯几何下界。
TEST_CASE("crop: detached line gate boundary at half cell width", "[skeleton][crop]") {
    const auto expanded_y1 = [](const common::Rect& box, int run_px) {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        draw_horizontal(gray, 355, 372, 250, 420);
        for (const int x : {240, 650}) {
            draw_horizontal(gray, 422, 459, x, x + 3);
        }
        draw_horizontal(gray, 460, 462, 120, 120 + run_px);
        return detail::expand_box_to_ink(gray, box, 12.0, kDeg, kPageH, kCut, 0, 560).y1();
    };
    CHECK(expanded_y1(common::Rect{100, 100, 700, 300}, 349) == 402);
    CHECK(expanded_y1(common::Rect{100, 100, 700, 300}, 350) >= 463);
    CHECK(expanded_y1(common::Rect{100, 100, 701, 300}, 349) == 402);
    CHECK(expanded_y1(common::Rect{100, 100, 701, 300}, 350) >= 463);
}
