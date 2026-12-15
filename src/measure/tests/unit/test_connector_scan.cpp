// M3c 五线谱 tie/slur 连音弧：分类 helper + 纯几何检测（staff 线/直线/bow/端点关联）。
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../staff/marks/connector_scan.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail::staff;

namespace {

constexpr double kDeg = 17.0;
constexpr int kWidth = 220;
constexpr int kHeight = 200;
// 五线谱线（裁片 y）；测试弧都画在谱表下方，避谱线删除干扰。
const std::vector<float> kStaffLines = {20.0f, 37.0f, 54.0f, 71.0f, 88.0f};

struct Canvas {
    std::vector<uint8_t> ink = std::vector<uint8_t>(static_cast<std::size_t>(kWidth) * kHeight, 0);

    void set(int x, int y) {
        if (x >= 0 && x < kWidth && y >= 0 && y < kHeight) {
            ink[static_cast<std::size_t>(y) * kWidth + x] = 1;
        }
    }

    // 2px 粗：与真实印刷弧厚度相当（1px 细线容易被去谱线 max_thickness 逻辑误切）。
    void thick_pixel(int x, int y) {
        set(x, y);
        set(x, y + 1);
    }

    void staff_lines() {
        for (const float line : kStaffLines) {
            const int y = static_cast<int>(std::lround(line));
            for (int x = 0; x < kWidth; ++x) {
                thick_pixel(x, y);
            }
        }
    }

    // 从 (x0,y0) 到 (x1,y1) 的弧：y 方向叠加 sag*sin(pi*t)，sag=0 即直线。
    void arc(int x0, int y0, int x1, int y1, double sag) {
        for (int x = x0; x <= x1; ++x) {
            const double t = static_cast<double>(x - x0) / static_cast<double>(x1 - x0);
            const double y = static_cast<double>(y0) + static_cast<double>(y1 - y0) * t +
                             sag * std::sin(3.14159265358979323846 * t);
            thick_pixel(x, static_cast<int>(std::lround(y)));
        }
    }
};

measure::NoteHead make_head(float cx, float cy, int line_index, int space_index) {
    measure::NoteHead head;
    head.cx = cx;
    head.cy = cy;
    head.box = common::Rect{static_cast<int>(cx) - 10, static_cast<int>(cy) - 8, 20, 16};
    head.line_index = line_index;
    head.space_index = space_index;
    head.position =
        line_index >= 0 ? measure::NoteHeadPosition::kOnLine : measure::NoteHeadPosition::kInSpace;
    head.fill = measure::NoteHeadFill::kFilled;
    head.width_deg = 1.0f;
    head.height_deg = 0.7f;
    return head;
}

std::vector<measure::ConnectorMark> detect(const Canvas& canvas,
                                           const std::vector<measure::NoteHead>& heads) {
    std::vector<measure::ConnectorMark> out;
    detail::detect_connectors(canvas.ink, kWidth, kHeight, kDeg, kStaffLines, heads,
                              std::vector<measure::Stem>{}, std::vector<measure::BeamMark>{},
                              std::vector<measure::FlagMark>{},
                              measure::StaffSymbolOptions::Connectors{}, out);
    return out;
}

} // namespace

TEST_CASE("connector: 同音高分类为 tie、不同音高分类为 slur", "[measure][staff][connector]") {
    const measure::NoteHead line2 = make_head(40.0f, 80.0f, 2, -1);
    const measure::NoteHead line2b = make_head(120.0f, 80.0f, 2, -1);
    const measure::NoteHead line4 = make_head(120.0f, 97.0f, 4, -1);
    const measure::NoteHead space2 = make_head(40.0f, 76.0f, -1, 2);
    const measure::NoteHead space2b = make_head(120.0f, 76.0f, -1, 2);
    CHECK(std::string(detail::connector_kind(line2, line2b, kDeg)) == "tie");
    CHECK(std::string(detail::connector_kind(space2, space2b, kDeg)) == "tie");
    CHECK(std::string(detail::connector_kind(line2, line4, kDeg)) == "slur");
    // |cy 差| <= 0.3deg 时即使线/间索引不同也判 tie（同音高微差）。
    const measure::NoteHead near = make_head(120.0f, 82.0f, 4, -1);
    CHECK(std::string(detail::connector_kind(line2, near, kDeg)) == "tie");
}

// 上半谱表 line 0/1、space 0/1：旧实现用 >=2 限制把同线/同间判定挡在上半谱表之外，只能靠
// same_y（|cy 差| <= 0.3deg = 5.1px）兜底；既有用例的 near 覆盖了 same_y 兜底。这里故意让
// 同线/同间两符头的 cy 差 6px，使 same_y 不成立，tie 只能由索引相等得出；保留 >=2 限制时
// 这些断言会得到 slur。
TEST_CASE("connector: 上半谱表 line 0/1 与 space 0/1 同线/同间判 tie",
          "[measure][staff][connector]") {
    const double deg = kDeg;
    // 同线：line 0/1。
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 20.0f, 0, -1),
                                             make_head(120.0f, 26.0f, 0, -1), deg)) == "tie");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 37.0f, 1, -1),
                                             make_head(120.0f, 43.0f, 1, -1), deg)) == "tie");
    // 同间：space 0/1。
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 28.5f, -1, 0),
                                             make_head(120.0f, 34.5f, -1, 0), deg)) == "tie");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 45.5f, -1, 1),
                                             make_head(120.0f, 51.5f, -1, 1), deg)) == "tie");
    // 反例：上半谱表不同线/不同间（cy 差 17px）仍判 slur；同时锁住哨兵：间内符头
    // line_index=-1、线上符头 space_index=-1，不能因 -1==-1 被误判同线/同间。
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 20.0f, 0, -1),
                                             make_head(120.0f, 37.0f, 1, -1), deg)) == "slur");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 28.5f, -1, 0),
                                             make_head(120.0f, 45.5f, -1, 1), deg)) == "slur");
}

// 下半谱表行为不变：line 2/3/4、space 2/3 的同线/同间（即使 cy 差 6px > 5.1px）仍判 tie，
// 不同线/不同间仍判 slur。
TEST_CASE("connector: 下半谱表 line 2/3/4 与 space 2/3 分类不变", "[measure][staff][connector]") {
    const double deg = kDeg;
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 54.0f, 2, -1),
                                             make_head(120.0f, 60.0f, 2, -1), deg)) == "tie");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 71.0f, 3, -1),
                                             make_head(120.0f, 77.0f, 3, -1), deg)) == "tie");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 88.0f, 4, -1),
                                             make_head(120.0f, 94.0f, 4, -1), deg)) == "tie");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 62.5f, -1, 2),
                                             make_head(120.0f, 68.5f, -1, 2), deg)) == "tie");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 79.5f, -1, 3),
                                             make_head(120.0f, 85.5f, -1, 3), deg)) == "tie");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 54.0f, 2, -1),
                                             make_head(120.0f, 71.0f, 3, -1), deg)) == "slur");
    CHECK(std::string(detail::connector_kind(make_head(40.0f, 62.5f, -1, 2),
                                             make_head(120.0f, 79.5f, -1, 3), deg)) == "slur");
}

TEST_CASE("connector: 两符头之间的细弧识别为 tie", "[measure][staff][connector]") {
    Canvas canvas;
    canvas.staff_lines();
    canvas.arc(52, 128, 128, 128, 10.0); // 谱表下方、向下弯的 tie
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 120.0f, 5, -1),
                                                  make_head(140.0f, 120.0f, 5, -1)};
    const std::vector<measure::ConnectorMark> connectors = detect(canvas, heads);
    REQUIRE(connectors.size() == 1);
    CHECK(connectors[0].kind == "tie");
    CHECK(connectors[0].from_head == 0);
    CHECK(connectors[0].to_head == 1);
    CHECK(connectors[0].box.width > 0);
    CHECK(connectors[0].box.height > 0);
    REQUIRE(connectors[0].points.size() >= 2);
    CHECK(connectors[0].points.front().x < connectors[0].points.back().x);
    // 折线是弧：中间列 y 明显低于两端连线（bow 闸的证据）。
    CHECK(connectors[0].points.front().y > 0.0f);
}

TEST_CASE("connector: 两符头之间的细弧按音高分类为 slur", "[measure][staff][connector]") {
    Canvas canvas;
    canvas.staff_lines();
    canvas.arc(52, 128, 128, 108, 8.0); // 右端高一档：不同音高
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 120.0f, 5, -1),
                                                  make_head(140.0f, 100.0f, 3, -1)};
    const std::vector<measure::ConnectorMark> connectors = detect(canvas, heads);
    REQUIRE(connectors.size() == 1);
    CHECK(connectors[0].kind == "slur");
    CHECK(connectors[0].from_head == 0);
    CHECK(connectors[0].to_head == 1);
}

TEST_CASE("connector: 直线被 bow 闸剔除", "[measure][staff][connector]") {
    Canvas canvas;
    canvas.staff_lines();
    canvas.arc(52, 128, 128, 128, 0.0); // 无弯曲：不是连音弧
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 120.0f, 5, -1),
                                                  make_head(140.0f, 120.0f, 5, -1)};
    CHECK(detect(canvas, heads).empty());
}

TEST_CASE("connector: 去谱线后不把谱线当弧", "[measure][staff][connector]") {
    Canvas canvas;
    canvas.staff_lines(); // 只有五条谱线 + 两个符头，无弧
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 120.0f, 5, -1),
                                                  make_head(140.0f, 120.0f, 5, -1)};
    CHECK(detect(canvas, heads).empty());
}

TEST_CASE("connector: 端点离符头太远时不关联", "[measure][staff][connector]") {
    Canvas canvas;
    canvas.staff_lines();
    // 右端停在 x=100，距右头中心 30px (>0.9deg) 且距其框边缘 20px (>0.8deg)。
    canvas.arc(52, 128, 100, 128, 8.0);
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 120.0f, 5, -1),
                                                  make_head(130.0f, 120.0f, 5, -1)};
    CHECK(detect(canvas, heads).empty());
}

// 连音弧一定是平滑弧线：把符头/横梁残迹串起来的折线（端点恰在符头中心、中间竖直跳 15px）
// bow/尺寸/端点闸都能过，只有轨迹平滑性闸能拒掉（parade M2 的 2 条黄色 FP 就是这种轨迹）。
TEST_CASE("connector: 折线轨迹（非平滑弧）被平滑性闸剔除", "[measure][staff][connector]") {
    Canvas canvas;
    canvas.staff_lines();
    // 阶梯折线：y=128 走一段 → 竖直跳 15px → y=113 走一段；两端落在符头中心附近。
    for (int x = 52; x <= 90; ++x) {
        canvas.thick_pixel(x, 128);
    }
    for (int y = 113; y <= 128; ++y) {
        canvas.thick_pixel(90, y);
    }
    for (int x = 90; x <= 128; ++x) {
        canvas.thick_pixel(x, 113);
    }
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 120.0f, 5, -1),
                                                  make_head(140.0f, 105.0f, 3, -1)};
    CHECK(detect(canvas, heads).empty());
}

TEST_CASE("connector: 低音长 slur 端点低于符头中心也能收", "[measure][staff][connector]") {
    Canvas canvas;
    canvas.staff_lines();
    // 模拟 M67：弧画在谱表下方，两端比符头中心低 1–2deg；固定 2.5deg ROI/0.8deg
    // 端点容差会把整条弧拒掉。
    canvas.arc(52, 145, 128, 125, 10.0);
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 120.0f, 5, -1),
                                                  make_head(140.0f, 100.0f, 3, -1)};
    const std::vector<measure::ConnectorMark> connectors = detect(canvas, heads);
    REQUIRE(connectors.size() == 1);
    CHECK(connectors[0].kind == "slur");
    CHECK(connectors[0].points.back().y > 100.0f);
}

// stem/beam/flag 的框可能带负坐标或越过裁片边界：夹到画内后再抹墨，不抛越界异常、不影响弧。
TEST_CASE("connector: 越界/负坐标的 stem、beam、flag 框夹到裁片内", "[measure][staff][connector]") {
    Canvas canvas;
    canvas.staff_lines();
    canvas.arc(52, 128, 128, 128, 10.0);
    const std::vector<measure::NoteHead> heads = {make_head(40.0f, 120.0f, 5, -1),
                                                  make_head(140.0f, 120.0f, 5, -1)};
    std::vector<measure::Stem> stems(2);
    stems[0].box = common::Rect{-5, -5, 10, 10}; // 负坐标：夹到 {0,0,6,6}
    stems[1].box = common::Rect{200, 190, 0, 0}; // 空 rect 外扩成 {199,189,2,2}（历史语义）
    std::vector<measure::BeamMark> beams(1);
    beams[0].quad = {common::PointF{210.0f, 10.0f}, common::PointF{230.0f, 10.0f},
                     common::PointF{230.0f, 15.0f}, common::PointF{210.0f, 15.0f}};
    std::vector<measure::FlagMark> flags(1);
    flags[0].box = common::Rect{-10, 150, 20, 10}; // 左越界：夹到 {0,149,11,12}
    std::vector<measure::ConnectorMark> connectors;
    detail::detect_connectors(canvas.ink, kWidth, kHeight, kDeg, kStaffLines, heads, stems, beams,
                              flags, measure::StaffSymbolOptions::Connectors{}, connectors);
    REQUIRE(connectors.size() == 1);
    CHECK(connectors[0].kind == "tie");
}
