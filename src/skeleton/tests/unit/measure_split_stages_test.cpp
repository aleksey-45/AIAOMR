// find_measure_boxes 的合成页回归：基本分格、入口守卫/warning 兜底、尾格伪格证据、
// 完整 TAB 带优先与不完整 TAB 带回退。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../measure_split_internal.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;

namespace {

constexpr int kPageW = 300;
constexpr int kPageH = 180;
constexpr double kCut = 128.0;

void draw_bar(detail::Gray& gray, int x, int width, int y0, int y1, uint8_t ink = 0) {
    for (int xx = x; xx < x + width; ++xx) {
        for (int y = y0; y < y1; ++y) {
            test_support::plot(gray, xx, y, ink);
        }
    }
}

detail::SystemCore make_staff_only_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 20;
    system.bottom = 170;
    system.deg = 10.0f;
    system.staff_lines = {40.0f, 50.0f, 60.0f, 70.0f, 80.0f};
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.lines = system.staff_lines;
    system.rows.push_back(row);
    return system;
}

bool is_rect(const common::Rect& rect, int x, int y, int width, int height) {
    return rect.x == x && rect.y == y && rect.width == width && rect.height == height;
}

bool has_warning(const std::vector<skeleton::SkeletonWarning>& warnings, const std::string& code,
                 const std::string& message) {
    for (const skeleton::SkeletonWarning& warning : warnings) {
        if (warning.code == code && warning.message == message) {
            return true;
        }
    }
    return false;
}

std::vector<common::Rect> boxes_of(const detail::Gray& gray, const detail::SystemCore& system,
                                   std::vector<skeleton::SkeletonWarning>& warnings,
                                   const common::Rect& content = {0, 0, kPageW, kPageH}) {
    return detail::find_measure_boxes(gray, system, content, kCut, warnings, {});
}

} // namespace

TEST_CASE("skeleton 切分 helper: 单 staff 四竖线切三格且框坐标稳定", "[skeleton][split]") {
    detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
    for (const int x : {20, 110, 200, 280}) {
        draw_bar(gray, x, 3, 38, 83);
    }
    const detail::SystemCore system = make_staff_only_system();
    std::vector<skeleton::SkeletonWarning> warnings;
    const auto boxes = boxes_of(gray, system, warnings);
    CHECK(warnings.empty());
    REQUIRE(boxes.size() == 3);
    CHECK(is_rect(boxes[0], 21, 20, 90, 150));
    CHECK(is_rect(boxes[1], 111, 20, 90, 150));
    CHECK(is_rect(boxes[2], 201, 20, 80, 150));
}

TEST_CASE("skeleton 切分 helper: 入口守卫与不足两竖线的 warning/兜底", "[skeleton][split]") {
    const detail::SystemCore system = make_staff_only_system();

    SECTION("空灰度页直接返回空框且不告警") {
        detail::Gray empty;
        std::vector<skeleton::SkeletonWarning> warnings;
        CHECK(boxes_of(empty, system, warnings).empty());
        CHECK(warnings.empty());
    }
    SECTION("TAB-only（无 staff_lines）由上层记根因 warning，此处不猜") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        detail::SystemCore tab_only = system;
        tab_only.staff_lines.clear();
        std::vector<skeleton::SkeletonWarning> warnings;
        CHECK(boxes_of(gray, tab_only, warnings).empty());
        CHECK(warnings.empty());
    }
    SECTION("内容带过窄：content band too small") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings, common::Rect{10, 0, 2, kPageH});
        CHECK(boxes.empty());
        REQUIRE(warnings.size() == 1);
        CHECK(has_warning(warnings, "no_barlines", "content band too small"));
    }
    SECTION("只有一条竖线：fewer than two consistent barlines + 整带兜底框") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        draw_bar(gray, 100, 3, 38, 83);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        REQUIRE(boxes.size() == 1);
        CHECK(is_rect(boxes[0], 0, 20, kPageW, 150));
        REQUIRE(warnings.size() == 1);
        CHECK(has_warning(warnings, "no_barlines", "fewer than two consistent barlines"));
    }
}

TEST_CASE("skeleton 切分 helper: 伪尾格只丢空白+整页边框线，真窄尾格保留", "[skeleton][split]") {
    const detail::SystemCore system = make_staff_only_system();
    auto make_page = []() {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        draw_bar(gray, 20, 3, 38, 83);
        draw_bar(gray, 110, 3, 38, 83);
        return gray;
    };

    SECTION("空白尾格 + 右边界竖线贯穿整页 → 丢伪尾格") {
        detail::Gray gray = make_page();
        draw_bar(gray, 280, 3, 0, kPageH);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        REQUIRE(boxes.size() == 1);
        CHECK(is_rect(boxes[0], 21, 20, 90, 150));
        CHECK(warnings.empty());
    }
    SECTION("空白尾格 + 普通谱带内小节线 → 保留尾格") {
        detail::Gray gray = make_page();
        draw_bar(gray, 280, 3, 38, 83);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        REQUIRE(boxes.size() == 2);
        CHECK(is_rect(boxes[0], 21, 20, 90, 150));
        CHECK(is_rect(boxes[1], 111, 20, 170, 150));
    }
    SECTION("尾格内有内容墨迹 + 整页边框线 → 宁可不丢") {
        detail::Gray gray = make_page();
        draw_bar(gray, 280, 3, 0, kPageH);
        test_support::plot(gray, 200, 45, 0);
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        REQUIRE(boxes.size() == 2);
        CHECK(is_rect(boxes[1], 111, 20, 170, 150));
    }
}

TEST_CASE("skeleton 切分 helper: 完整 TAB 带优先，不完整 TAB 带回退五线带", "[skeleton][split]") {
    auto make_mixed = [](const std::vector<float>& tab_lines) {
        detail::SystemCore system = make_staff_only_system();
        skeleton::SystemRow tab;
        tab.kind = skeleton::RowKind::kTab;
        tab.lines = tab_lines;
        system.tab_lines = tab_lines;
        system.rows.push_back(tab);
        return system;
    };

    SECTION("TAB 带可信且有内部竖线：优先 TAB 带（staff 少一条竖线）") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        for (const int x : {20, 110, 280}) {
            draw_bar(gray, x, 3, 38, 83); // staff 带缺 x=200 竖线
        }
        for (const int x : {20, 110, 200, 280}) {
            draw_bar(gray, x, 3, 98, 148); // TAB 带高 50px >= 2.5deg
        }
        detail::SystemCore system = make_mixed({100.0f, 115.0f, 130.0f, 145.0f});
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 3);
        CHECK(is_rect(boxes[0], 21, 20, 90, 150));
        CHECK(is_rect(boxes[1], 111, 20, 90, 150));
        CHECK(is_rect(boxes[2], 201, 20, 80, 150));
    }
    SECTION("TAB 带高度不足（拼接缝窄带）：trusted=false，回退 staff 带") {
        detail::Gray gray = test_support::blank_page(kPageW, kPageH, 255);
        for (const int x : {20, 110, 280}) {
            draw_bar(gray, x, 3, 38, 83);
        }
        // tab_lines 间距 6px：tab_top=98、tab_bottom=121 → 23px < round(2.5*10)=25px。
        for (const int x : {20, 110, 200, 280}) {
            draw_bar(gray, x, 3, 98, 121);
        }
        detail::SystemCore system = make_mixed({100.0f, 106.0f, 112.0f, 118.0f});
        std::vector<skeleton::SkeletonWarning> warnings;
        const auto boxes = boxes_of(gray, system, warnings);
        CHECK(warnings.empty());
        REQUIRE(boxes.size() == 2);
        CHECK(is_rect(boxes[0], 21, 20, 90, 150));
        CHECK(is_rect(boxes[1], 111, 20, 170, 150));
    }
}
