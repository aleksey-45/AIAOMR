// M3c TAB 滑音：SlideKind 名字/几何映射、斜线检测（块内笔画剔除、远离不关联、方向与左右侧）。
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../tab/tab_digits.hpp"
#include "../../tab/tab_slides.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail;

namespace {

// 最小二值墨水画布：band 局部坐标，行 0 对应输入图 y=band_top。
struct InkCanvas {
    int width{120};
    int height{80};
    std::vector<uint8_t> mask;
    // 一个数字块（输入图像素坐标；band_top=10 => 局部 y 减 10）。
    std::vector<detail::TabBlock> blocks;

    InkCanvas() : mask(static_cast<std::size_t>(width) * height, 0) {
        detail::TabBlock block;
        block.box = common::Rect{50, 40, 16, 20};  // 输入图坐标：y 40..60
        block.string = 2;
        block.readable = true;
        block.value = 2;
        blocks.push_back(block);
    }

    static constexpr int kBandTop = 10;

    // 输入图坐标 → band 局部坐标后画线（Bresenham，2px 粗：1px 细线在 Hough 投票里会被
    // 相邻角度 bin 摊薄而低于阈值，真实滑音线也是 2px 以上）。
    void draw(int x1, int y1, int x2, int y2) {
        int x = x1;
        int y = y1 - kBandTop;
        const int target_y = y2 - kBandTop;
        const int dx = std::abs(x2 - x1);
        const int dy = -std::abs(target_y - y);
        const int sx = x1 < x2 ? 1 : -1;
        const int sy = y < target_y ? 1 : -1;
        int error = dx + dy;
        while (true) {
            for (int offset = 0; offset < 2; ++offset) {
                if (x >= 0 && x < width && y + offset >= 0 && y + offset < height) {
                    mask[static_cast<std::size_t>(y + offset) * width + x] = 1;
                }
            }
            if (x == x2 && y == target_y) {
                break;
            }
            const int doubled = 2 * error;
            if (doubled >= dy) {
                error += dy;
                x += sx;
            }
            if (doubled <= dx) {
                error += dx;
                y += sy;
            }
        }
    }
};

std::vector<detail::TabSlide> detect(const InkCanvas& canvas, double spacing = 20.0) {
    const measure::MeasureThresholds thresholds;
    return detail::detect_slides_in_ink(canvas.mask, canvas.width, canvas.height,
                                        InkCanvas::kBandTop, canvas.blocks, spacing,
                                        thresholds.tab_slides);
}

}  // namespace

TEST_CASE("tab slide: SlideKind 名字映射稳定", "[measure][tab][slides]") {
    CHECK(measure::slide_kind_name(measure::SlideKind::kIntoFromAbove) == "intoFromAbove");
    CHECK(measure::slide_kind_name(measure::SlideKind::kIntoFromBelow) == "intoFromBelow");
    CHECK(measure::slide_kind_name(measure::SlideKind::kOutUpwards) == "outUpwards");
    CHECK(measure::slide_kind_name(measure::SlideKind::kOutDownwards) == "outDownwards");
    CHECK(measure::slide_kind_name(measure::SlideKind::kShiftSlideTo) == "shiftSlideTo");
    CHECK(measure::slide_kind_name(measure::SlideKind::kLegatoSlideTo) == "legatoSlideTo");
}

TEST_CASE("tab slide: 左右侧 + 上下方向映射到滑音类型", "[measure][tab][slides]") {
    CHECK(detail::slide_kind_for(true, true) == measure::SlideKind::kIntoFromBelow);
    CHECK(detail::slide_kind_for(true, false) == measure::SlideKind::kIntoFromAbove);
    CHECK(detail::slide_kind_for(false, true) == measure::SlideKind::kOutUpwards);
    CHECK(detail::slide_kind_for(false, false) == measure::SlideKind::kOutDownwards);
}

TEST_CASE("tab slide: 数字左侧上升斜线 = intoFromBelow", "[measure][tab][slides]") {
    InkCanvas canvas;
    canvas.draw(30, 56, 44, 43);  // 块左缘 x=50；斜线右端 44，间隙 6 <= 1.2*20
    const std::vector<detail::TabSlide> slides = detect(canvas);
    REQUIRE(slides.size() == 1);
    CHECK(slides[0].block_index == 0);
    CHECK(slides[0].side_left);
    CHECK(slides[0].up);
    CHECK(slides[0].length_deg >= 0.5);
    // 框与墨迹都用输入图坐标（band_top=10 已加回）。
    CHECK(slides[0].box.y >= InkCanvas::kBandTop);
    CHECK(slides[0].box.x >= 28);
    CHECK(slides[0].box.x <= 32);
    REQUIRE(slides[0].ink.size() >= 2);
    CHECK(slides[0].ink.front().y >= static_cast<float>(InkCanvas::kBandTop));
}

TEST_CASE("tab slide: 数字右侧下降斜线 = outDownwards", "[measure][tab][slides]") {
    InkCanvas canvas;
    canvas.draw(70, 43, 84, 56);  // 块右缘 x=66；斜线左端 70，间隙 4
    const std::vector<detail::TabSlide> slides = detect(canvas);
    REQUIRE(slides.size() == 1);
    CHECK(slides[0].block_index == 0);
    CHECK_FALSE(slides[0].side_left);
    CHECK_FALSE(slides[0].up);
}

TEST_CASE("tab slide: 斜线落在数字块内部时视为数字笔画剔除", "[measure][tab][slides]") {
    InkCanvas canvas;
    canvas.draw(52, 42, 63, 57);  // 完全落在块框 (50,40,16,20) 内
    CHECK(detect(canvas).empty());
}

TEST_CASE("tab slide: 远离数字块的斜线不关联", "[measure][tab][slides]") {
    InkCanvas canvas;
    canvas.draw(5, 30, 19, 44);  // 水平间隙 50-19=31 > 1.2*20
    CHECK(detect(canvas).empty());
}

TEST_CASE("tab slide: 斜线与数字块水平重叠时视为笔画不关联", "[measure][tab][slides]") {
    InkCanvas canvas;
    // 与块框 (50,40,16,20) 水平重叠 6px、自重叠比例约 0.42（低于 self_overlap 0.5）。
    canvas.draw(44, 50, 56, 62);
    CHECK(detect(canvas).empty());
}

TEST_CASE("tab slide: 两侧都有数字块的斜线不猜 shift/legato", "[measure][tab][slides]") {
    InkCanvas canvas;
    canvas.blocks.clear();
    detail::TabBlock left;
    left.box = common::Rect{20, 40, 16, 20};
    left.readable = true;
    detail::TabBlock right;
    right.box = common::Rect{60, 40, 16, 20};
    right.readable = true;
    canvas.blocks.push_back(left);
    canvas.blocks.push_back(right);
    // 夹在两个数字之间（左侧 gap 4、右侧 gap 8，都在 1.2 弦距内）。
    canvas.draw(40, 56, 52, 44);
    CHECK(detect(canvas).empty());
}

TEST_CASE("tab slide: 同块同侧只保留最长的一条", "[measure][tab][slides]") {
    InkCanvas canvas;
    canvas.draw(30, 50, 38, 42);  // 短：长 11.3
    canvas.draw(30, 62, 44, 48);  // 长：长 19.8，仍是左侧上升
    const std::vector<detail::TabSlide> slides = detect(canvas);
    REQUIRE(slides.size() == 1);
    CHECK(slides[0].side_left);
    CHECK(slides[0].up);
    CHECK(slides[0].length_deg > 0.8);
}

TEST_CASE("tab slide: 邻域回填只接受与本格边界带相交的斜线", "[measure][tab][slides][margin]") {
    constexpr int width = 100;
    // 完全落在本格图内：直接接受（base 图 Hough 随机性补检）。
    CHECK(detail::margin_slide_accepted(common::Rect{10, 10, 10, 10}, width));
    CHECK(detail::margin_slide_accepted(common::Rect{0, 10, 10, 10}, width));
    CHECK(detail::margin_slide_accepted(common::Rect{90, 10, 10, 10}, width));

    // 左邻域内部（映射回本格 x=-30..-20）：旧判据 x<=2 恒真；新判据不接受。
    CHECK_FALSE(detail::margin_slide_accepted(common::Rect{-30, 10, 10, 10}, width));
    // 左邻域但跨本格左边界：贴边截断，接受。
    CHECK(detail::margin_slide_accepted(common::Rect{-5, 10, 10, 10}, width));
    // 完全在左邻域、但距本格边界 <=2px：落在边界容差带内，接受。
    CHECK(detail::margin_slide_accepted(common::Rect{-12, 10, 10, 10}, width));
    CHECK_FALSE(detail::margin_slide_accepted(common::Rect{-14, 10, 10, 10}, width));

    // 右邻域内部（x=110..120）：不接受；跨右边界或刚出边界 <=2px：接受。
    CHECK_FALSE(detail::margin_slide_accepted(common::Rect{110, 10, 10, 10}, width));
    CHECK(detail::margin_slide_accepted(common::Rect{95, 10, 10, 10}, width));
    CHECK(detail::margin_slide_accepted(common::Rect{101, 10, 10, 10}, width));
    CHECK_FALSE(detail::margin_slide_accepted(common::Rect{103, 10, 10, 10}, width));

    CHECK_FALSE(detail::margin_slide_accepted(common::Rect{10, 10, 10, 10}, 0));
}

TEST_CASE("measure dump: schema_version=2 与 slide 字段/证据点序列化", "[measure][tab][slides]") {
    measure::MeasureData data;
    data.index = 7;
    measure::TabColumn column;
    column.x_ratio = 0.5f;
    column.confidence = 0.9;
    measure::TabNote note;
    note.string = 2;
    note.fret = 12;
    note.slide_in = measure::SlideKind::kIntoFromBelow;
    note.slide_out = measure::SlideKind::kOutDownwards;
    column.notes.push_back(note);
    data.columns.push_back(column);
    measure::Evidence slide;
    slide.kind = "tab_slide";
    slide.box = common::Rect{10, 20, 6, 8};
    slide.label = "slide intoFromBelow A:12";
    slide.points = {common::PointF{10.0f, 24.0f}, common::PointF{15.0f, 20.0f}};
    data.evidence.push_back(slide);
    measure::Evidence digit;
    digit.kind = "tab_digit";
    digit.box = common::Rect{20, 20, 6, 10};
    digit.label = "A:12";
    digit.confidence = 0.9;
    data.evidence.push_back(digit);

    measure::MeasureResult result;
    measure::MeasureCell cell;
    cell.measure = data;
    result.cells.push_back(std::move(cell));
    const common::Json json = measure::to_json(result);
    REQUIRE(json.at("schema_version").get<int>() == 2);
    const common::Json& note_json = json.at("measures").at(0).at("columns").at(0).at("notes").at(0);
    CHECK(note_json.at("slide_in").get<std::string>() == "intoFromBelow");
    CHECK(note_json.at("slide_out").get<std::string>() == "outDownwards");
    const common::Json& evidence = json.at("measures").at(0).at("evidence");
    CHECK(evidence.at(0).at("kind").get<std::string>() == "tab_slide");
    REQUIRE(evidence.at(0).contains("points"));
    REQUIRE(evidence.at(0).at("points").size() == 2);
    CHECK(evidence.at(0).at("points").at(0).at(0).get<float>() == 10.0f);
    CHECK(evidence.at(0).at("points").at(1).at(1).get<float>() == 20.0f);
    // 普通证据（空 points）不带 points 键，schema 与旧口径一致。
    CHECK_FALSE(evidence.at(1).contains("points"));

    // 没有滑音的 note 不输出 slide 键。
    measure::TabNote plain;
    plain.string = 1;
    plain.fret = 3;
    measure::TabColumn plain_column;
    plain_column.notes.push_back(plain);
    measure::MeasureData plain_data;
    plain_data.index = 8;
    plain_data.columns.push_back(plain_column);
    const common::Json plain_note =
        measure::to_json(plain_data).at("columns").at(0).at("notes").at(0);
    CHECK_FALSE(plain_note.contains("slide_in"));
    CHECK_FALSE(plain_note.contains("slide_out"));
}

TEST_CASE("tab slide: 连续性校验：逐列有墨的连续真滑音通过", "[measure][tab][slides]") {
    InkCanvas canvas;
    canvas.draw(30, 56, 44, 43);
    const std::vector<detail::TabSlide> slides = detect(canvas);
    REQUIRE(slides.size() == 1);
    CHECK(slides[0].block_index == 0);
    CHECK(slides[0].side_left);
    CHECK(slides[0].up);
    // 沿 Hough 段 x 每列在既有跟踪带内都有墨：证据折线列数 = 段覆盖列数（dx+1）。
    CHECK(slides[0].ink.size() == static_cast<std::size_t>(slides[0].box.width + 1));
}

TEST_CASE("tab slide: 连续性校验：有孔/不连续的桥接伪斜线被拒", "[measure][tab][slides]") {
    SECTION("段中缺 1 列（Hough 的 maxLineGap 仍会把它桥接成整段斜线）") {
        InkCanvas canvas;
        canvas.draw(30, 56, 44, 43);
        for (int y = 0; y < canvas.height; ++y) {
            canvas.mask[static_cast<std::size_t>(y) * canvas.width + 36] = 0;
        }
        CHECK(detect(canvas).empty());
    }
    SECTION("两段分离墨迹间留 4 列白隙（spacing 45，与 c27 的桥接量级一致）") {
        InkCanvas canvas;
        canvas.draw(10, 62, 40, 32);
        for (int x = 25; x < 29; ++x) {
            for (int y = 0; y < canvas.height; ++y) {
                canvas.mask[static_cast<std::size_t>(y) * canvas.width + x] = 0;
            }
        }
        CHECK(detect(canvas, 45.0).empty());
    }
}
