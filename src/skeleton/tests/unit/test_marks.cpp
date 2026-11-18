// S3b 结构记号（小节线/反复/xN/ending/导航候选）单测。
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../internal.hpp"
#include "marks_test_utils.hpp"

namespace {

using aiaomr::common::Rect;
using aiaomr::skeleton::BarlineKind;
using aiaomr::skeleton::detail::StructureMarks;
using aiaomr::skeleton::detail::SystemCore;
using aiaomr::skeleton::test::draw_repeat_dots;
using aiaomr::skeleton::test::draw_staves;
using aiaomr::skeleton::test::draw_text_digit;
using aiaomr::skeleton::test::draw_x_glyph;
using aiaomr::skeleton::test::fill_rect;
using aiaomr::skeleton::test::make_rgb;
using aiaomr::skeleton::test::make_system;

constexpr int kSpacing = 20;
constexpr int kStaffTop = 100;
constexpr int kStaffX0 = 60;
constexpr int kStaffX1 = 1100;
constexpr int kStaffBottom = kStaffTop + 4 * kSpacing;

struct MarksPage {
    aiaomr::common::Image image;
    SystemCore system;
    std::vector<Rect> boxes;
};

MarksPage make_marks_page() {
    MarksPage page;
    page.image = make_rgb(1200, 420);
    page.system = make_system(0, kStaffTop, kSpacing, kStaffX0, kStaffX1);
    draw_staves(page.image, page.system, kStaffX0, kStaffX1);
    page.boxes = {Rect{100, page.system.top, 300, page.system.bottom - page.system.top},
                  Rect{400, page.system.top, 300, page.system.bottom - page.system.top},
                  Rect{700, page.system.top, 300, page.system.bottom - page.system.top}};
    return page;
}

StructureMarks detect(const MarksPage& page) {
    const auto gray = aiaomr::skeleton::test::to_gray_of(page.image);
    return aiaomr::skeleton::detail::detect_structure_marks(
        gray, page.system, page.boxes, aiaomr::skeleton::detail::adaptive_cut(gray));
}

void draw_barline(aiaomr::common::Image& image, int x, int thickness = 2) {
    fill_rect(image, x, kStaffTop, thickness, kStaffBottom - kStaffTop);
}

const aiaomr::skeleton::detail::BarlineHit* find_barline(const StructureMarks& marks, int box) {
    for (const auto& hit : marks.barlines) {
        if (hit.box == box) {
            return &hit;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("S3 marks: 单小节线/双小节线/终止线按线数与粗细分类", "[skeleton][marks]") {
    SECTION("single") {
        MarksPage page = make_marks_page();
        draw_barline(page.image, 400);
        draw_barline(page.image, 700);
        const StructureMarks marks = detect(page);
        REQUIRE(marks.barlines.size() == 2);
        REQUIRE(find_barline(marks, 0) != nullptr);
        CHECK(find_barline(marks, 0)->kind == BarlineKind::kSingle);
        CHECK(find_barline(marks, 1)->kind == BarlineKind::kSingle);
    }
    SECTION("double：两条同粗细细线") {
        MarksPage page = make_marks_page();
        draw_barline(page.image, 398);
        draw_barline(page.image, 406);
        const StructureMarks marks = detect(page);
        REQUIRE(find_barline(marks, 0) != nullptr);
        CHECK(find_barline(marks, 0)->kind == BarlineKind::kDouble);
    }
    SECTION("final：细线 + 粗线") {
        MarksPage page = make_marks_page();
        draw_barline(page.image, 396);
        draw_barline(page.image, 406, 12);
        const StructureMarks marks = detect(page);
        REQUIRE(find_barline(marks, 0) != nullptr);
        CHECK(find_barline(marks, 0)->kind == BarlineKind::kFinal);
    }
}

TEST_CASE("S3 marks: 反复记号 |: / :| / :|: 用线簇 + 圆点分类", "[skeleton][marks]") {
    SECTION("repeatStart") {
        MarksPage page = make_marks_page();
        draw_barline(page.image, 388, 12);
        draw_barline(page.image, 404);
        draw_repeat_dots(page.image, 410, kStaffTop, kSpacing);
        const StructureMarks marks = detect(page);
        // 分格边界上的 |: 归属右侧格（box1）的左缘：旧实现记在左格右缘，会与 box0 的
        // 普通小节线落到同一个 display measure（Lead 2026-11-18 报的重复缺陷）。
        REQUIRE(find_barline(marks, 1) != nullptr);
        CHECK(find_barline(marks, 1)->kind == BarlineKind::kRepeatStart);
        CHECK(find_barline(marks, 1)->left_edge);
        CHECK(find_barline(marks, 0) == nullptr);
    }
    SECTION("repeatEnd") {
        MarksPage page = make_marks_page();
        draw_repeat_dots(page.image, 370, kStaffTop, kSpacing);
        draw_barline(page.image, 388);
        draw_barline(page.image, 398, 12);
        const StructureMarks marks = detect(page);
        REQUIRE(find_barline(marks, 0) != nullptr);
        CHECK(find_barline(marks, 0)->kind == BarlineKind::kRepeatEnd);
    }
    SECTION("repeatBoth") {
        MarksPage page = make_marks_page();
        draw_repeat_dots(page.image, 370, kStaffTop, kSpacing);
        draw_barline(page.image, 388);
        draw_barline(page.image, 400, 12);
        draw_repeat_dots(page.image, 410, kStaffTop, kSpacing);
        const StructureMarks marks = detect(page);
        REQUIRE(find_barline(marks, 0) != nullptr);
        CHECK(find_barline(marks, 0)->kind == BarlineKind::kRepeatBoth);
    }
}

TEST_CASE("S3 marks: 系统首格的 |: 被切开时记在首格内", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    // box0 跨度 100..400；在 240 处画 |:（离分格边界 > 0.8deg）。
    draw_barline(page.image, 240, 12);
    draw_barline(page.image, 256);
    draw_repeat_dots(page.image, 262, kStaffTop, kSpacing);
    const StructureMarks marks = detect(page);
    REQUIRE(find_barline(marks, 0) != nullptr);
    CHECK(find_barline(marks, 0)->kind == BarlineKind::kRepeatStart);
}

TEST_CASE("S3 marks: 无圆点的孤立内部竖线是装饰，不产记号", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    draw_barline(page.image, 240);
    const StructureMarks marks = detect(page);
    CHECK(marks.barlines.empty());
}

TEST_CASE("S3 marks: kletka 式 xN 次数从 '4x' 字形读出", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    Rect& last = page.boxes.back();
    last = Rect{700, page.system.top, 300, page.system.bottom - page.system.top};
    const int digit_x = 1006;
    const int digit_height = 34;
    const int digit_y = kStaffTop - 52;
    const int glyph_width = draw_text_digit(page.image, 4, digit_x, digit_y, digit_height);
    draw_x_glyph(page.image, digit_x + glyph_width + 3, digit_y + 10, 20);
    const StructureMarks marks = detect(page);
    REQUIRE(marks.repeats.size() == 1);
    CHECK(marks.repeats.front().times == 4);
    // xN 落在系统末格（没有反复终止格时）。
    CHECK(marks.repeats.front().box == 2);
    CHECK(marks.warnings.empty());
}

TEST_CASE("S3 marks: 反复终止格上的 xN 记在该格", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    draw_repeat_dots(page.image, 970, kStaffTop, kSpacing);
    draw_barline(page.image, 990);
    draw_barline(page.image, 1010, 12);
    const int digit_x = 1002;
    const int glyph_width = draw_text_digit(page.image, 4, digit_x, kStaffTop - 52, 34);
    draw_x_glyph(page.image, digit_x + glyph_width + 3, kStaffTop - 42, 20);
    const StructureMarks marks = detect(page);
    REQUIRE(find_barline(marks, 2) != nullptr);
    CHECK(find_barline(marks, 2)->kind == BarlineKind::kRepeatEnd);
    REQUIRE(marks.repeats.size() == 1);
    CHECK(marks.repeats.front().times == 4);
    CHECK(marks.repeats.front().box == 2);
}

TEST_CASE("S3 marks: 谱表上方符梁/长横条不产 ending 假阳性", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    // 与真实符梁同形：细长横条（无端点钩、无 1./2. 数字）。
    fill_rect(page.image, 120, kStaffTop - 36, 620, 2);
    // 只跨一格的宽横条（即便有钩）也不记 ending。
    fill_rect(page.image, 120, kStaffTop - 24, 260, 2);
    fill_rect(page.image, 120, kStaffTop - 24, 2, 10);
    fill_rect(page.image, 378, kStaffTop - 24, 2, 10);
    const StructureMarks marks = detect(page);
    CHECK(marks.endings.empty());
    CHECK(marks.warnings.empty());
}

TEST_CASE("S3 marks: volta 括号 + 两端钩 + pass 数字才记 ending", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    const int bracket_y = kStaffTop - 44;
    fill_rect(page.image, 110, bracket_y, 880, 2);      // 跨 box0..box2 的括号
    fill_rect(page.image, 110, bracket_y, 2, 12);       // 左端向下钩
    fill_rect(page.image, 988, bracket_y, 2, 12);       // 右端向下钩
    draw_text_digit(page.image, 2, 124, bracket_y - 26, 22);
    const StructureMarks marks = detect(page);
    REQUIRE(marks.endings.size() == 1);
    CHECK(marks.endings.front().from_box == 0);
    CHECK(marks.endings.front().to_box == 2);
    CHECK(marks.endings.front().pass == 2);
}

TEST_CASE("S3 marks: 有钩但 pass 不可读时静默跳过（不猜 ending）", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    const int bracket_y = kStaffTop - 44;
    fill_rect(page.image, 110, bracket_y, 880, 2);
    fill_rect(page.image, 110, bracket_y, 2, 12);
    fill_rect(page.image, 988, bracket_y, 2, 12);
    const StructureMarks marks = detect(page);
    CHECK(marks.endings.empty());
    CHECK(marks.warnings.empty());
}

TEST_CASE("S3 marks: 导航文字候选只报 warning，不硬猜 NavigationHit", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    int x = 500;
    for (int index = 0; index < 4; ++index) {
        const int width = draw_text_digit(page.image, 2, x, kStaffTop - 52, 20);
        x += width + 4;
    }
    const StructureMarks marks = detect(page);
    CHECK(marks.navigations.empty());
    bool has_navigation_warning = false;
    for (const auto& warning : marks.warnings) {
        has_navigation_warning = has_navigation_warning || warning.code == "navigation_candidate";
    }
    CHECK(has_navigation_warning);
}

TEST_CASE("S3 marks: 检出结果确定（同输入两跑一致）", "[skeleton][marks]") {
    MarksPage page = make_marks_page();
    draw_barline(page.image, 398);
    draw_barline(page.image, 406);
    draw_repeat_dots(page.image, 690, kStaffTop, kSpacing);
    draw_barline(page.image, 700);
    draw_barline(page.image, 712, 12);
    const StructureMarks first = detect(page);
    const StructureMarks second = detect(page);
    REQUIRE(first.barlines.size() == second.barlines.size());
    for (std::size_t index = 0; index < first.barlines.size(); ++index) {
        CHECK(first.barlines[index].box == second.barlines[index].box);
        CHECK(first.barlines[index].kind == second.barlines[index].kind);
    }
    CHECK(first.warnings.size() == second.warnings.size());
}
