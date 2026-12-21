// M3 staff 侧滑音斜线：连通域直线拟合 + 符头关联 + 形态闸。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../staff/marks/mark_ink.hpp"
#include "../../staff/marks/slide_scan.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail::staff;

namespace {

constexpr double kDeg = 20.0;
constexpr int kWidth = 240;
constexpr int kHeight = 150;
const std::vector<float> kStaffLines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};

struct Canvas {
    std::vector<uint8_t> ink = std::vector<uint8_t>(static_cast<std::size_t>(kWidth) * kHeight, 0);

    void set(int x, int y) {
        if (x >= 0 && x < kWidth && y >= 0 && y < kHeight) {
            ink[static_cast<std::size_t>(y) * kWidth + x] = 1;
        }
    }

    void staff_lines() {
        for (const float line : kStaffLines) {
            const int y = static_cast<int>(std::lround(line));
            for (int x = 0; x < kWidth; ++x) {
                set(x, y);
            }
        }
    }

    // 3px 粗斜线：与印刷滑线厚度相当（deg=20 时约 0.15deg）。
    void slash(int x0, int y0, int x1, int y1) {
        const int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
        for (int step = 0; step <= steps; ++step) {
            const double t = static_cast<double>(step) / std::max(1, steps);
            const int x = static_cast<int>(std::lround(x0 + (x1 - x0) * t));
            const int y = static_cast<int>(std::lround(y0 + (y1 - y0) * t));
            for (int offset = 0; offset < 3; ++offset) {
                set(x, y + offset);
            }
        }
    }

    void block(int x0, int y0, int width, int height) {
        for (int y = y0; y < y0 + height; ++y) {
            for (int x = x0; x < x0 + width; ++x) {
                set(x, y);
            }
        }
    }
};

measure::NoteHead make_head(float cx, float cy) {
    measure::NoteHead head;
    head.cx = cx;
    head.cy = cy;
    head.box = common::Rect{static_cast<int>(cx) - 10, static_cast<int>(cy) - 8, 20, 16};
    head.line_index = 2;
    head.space_index = -1;
    head.position = measure::NoteHeadPosition::kOnLine;
    head.fill = measure::NoteHeadFill::kFilled;
    head.width_deg = 1.0f;
    head.height_deg = 0.7f;
    return head;
}

std::vector<measure::StaffSlide> detect(const Canvas& canvas,
                                        const std::vector<measure::NoteHead>& heads) {
    std::vector<measure::StaffSlide> out;
    measure::StaffSymbolOptions::Slides options;
    cv::Mat ink(kHeight, kWidth, CV_8U, const_cast<uint8_t*>(canvas.ink.data()));
    cv::Mat clean = detail::clean_staff_marks(ink, kStaffLines, {}, {}, {});
    detail::detect_staff_slides(ink, clean, kDeg, heads, options, out);
    return out;
}

} // namespace

TEST_CASE("staff slide: 贴住符头的斜线输出一条并关联该符头", "[measure][staff][slide]") {
    Canvas canvas;
    canvas.staff_lines();
    // 符头在 (100,100)；斜线在其右上方，端点距符头框 ~7px。
    canvas.slash(114, 108, 134, 86);
    const std::vector<measure::NoteHead> heads = {make_head(100.0f, 100.0f)};

    const std::vector<measure::StaffSlide> slides = detect(canvas, heads);
    REQUIRE(slides.size() == 1);
    CHECK(slides[0].from_head == 0);
    CHECK(slides[0].to_head == 0);
    CHECK(slides[0].box.width > 10);
    CHECK(slides[0].points.front().y > slides[0].points.back().y); // 左下 → 右上
}

TEST_CASE("staff slide: 远离符头的斜线不输出", "[measure][staff][slide]") {
    Canvas canvas;
    canvas.staff_lines();
    canvas.slash(196, 136, 214, 116);
    const std::vector<measure::NoteHead> heads = {make_head(100.0f, 100.0f)};

    CHECK(detect(canvas, heads).empty());
}

TEST_CASE("staff slide: 近水平/近竖直的墨迹被角度闸剔除", "[measure][staff][slide]") {
    Canvas canvas;
    canvas.staff_lines();
    canvas.slash(114, 100, 150, 100); // 0°
    canvas.slash(120, 40, 124, 78);   // 84°
    const std::vector<measure::NoteHead> heads = {make_head(100.0f, 100.0f)};

    CHECK(detect(canvas, heads).empty());
}

TEST_CASE("staff slide: 实心块（填充率过高）不当作斜线", "[measure][staff][slide]") {
    Canvas canvas;
    canvas.staff_lines();
    // 斜线外接框内塞满墨：填充率 1.0，超过 max_fill。
    canvas.block(116, 86, 20, 22);
    const std::vector<measure::NoteHead> heads = {make_head(100.0f, 100.0f)};

    CHECK(detect(canvas, heads).empty());
}

TEST_CASE("staff slide: 角度门 10°–75°（10° 可检出，9°/76° 拒绝）", "[measure][staff][slide]") {
    SECTION("10.6° 的符头对滑线可检出") {
        Canvas canvas;
        canvas.staff_lines();
        canvas.slash(60, 106, 140, 91); // dx=80, dy=-15 → 10.6°
        const std::vector<measure::NoteHead> heads = {make_head(40.0f, 100.0f),
                                                      make_head(160.0f, 100.0f)};
        const std::vector<measure::StaffSlide> slides = detect(canvas, heads);
        REQUIRE(slides.size() == 1);
        CHECK(slides[0].from_head == 0);
        CHECK(slides[0].to_head == 1);
    }

    SECTION("9.2° 被下限拒绝") {
        Canvas canvas;
        canvas.staff_lines();
        canvas.slash(60, 106, 140, 93); // dx=80, dy=-13 → 9.2°
        const std::vector<measure::NoteHead> heads = {make_head(40.0f, 100.0f),
                                                      make_head(160.0f, 100.0f)};
        CHECK(detect(canvas, heads).empty());
    }

    SECTION("76° 被上限拒绝") {
        Canvas canvas;
        canvas.staff_lines();
        canvas.slash(52, 60, 68, 124); // dx=16, dy=64 → 76.0°
        const std::vector<measure::NoteHead> heads = {make_head(30.0f, 60.0f),
                                                      make_head(86.0f, 105.0f)};
        CHECK(detect(canvas, heads).empty());
    }
}
