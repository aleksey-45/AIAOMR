// 符头救援回归：实心符头与符尾/连音弧粘连时模板 NCC 掉到 0.72 以下、全音符环 NCC 只有
// 0.45 左右，旧实现会整行/整格漏掉（da_shi V 行模式页 cell18/96/25/52/53）。这里用合成
// 五线带回归“粘连实心头仍能检出、全音符环仍能检出”，并守住休止钩不会被误救成符头。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../staff/head/internal.hpp"
#include "../../staff/symbols/internal.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace headscan = aiaomr::measure::detail::headscan;
namespace staff = aiaomr::measure::detail::staff;

namespace {

constexpr double kDeg = 20.0;
constexpr int kWidth = 280;
constexpr int kHeight = 190;
constexpr int kStaffTop = 60;
constexpr uint8_t kPaper = 245;
constexpr uint8_t kInk = 30;

common::Image blank_image(int height = kHeight) {
    common::Image image;
    image.width = kWidth;
    image.height = height;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(kWidth) * height, kPaper);
    return image;
}

void plot(common::Image& image, int x, int y) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
        return;
    }
    image.row(y)[x] = kInk;
}

void fill_ellipse(common::Image& image, double cx, double cy, double a, double b, double angle_deg,
                  bool ring_only, double inner_ratio) {
    const double theta = angle_deg * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(theta);
    const double sn = std::sin(theta);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const double dx = x - cx;
            const double dy = y - cy;
            const double lx = dx * cs + dy * sn;
            const double ly = -dx * sn + dy * cs;
            const double outer = (lx * lx) / (a * a) + (ly * ly) / (b * b);
            if (outer > 1.0) {
                continue;
            }
            if (ring_only) {
                if (outer < inner_ratio * inner_ratio) {
                    continue;
                }
            }
            plot(image, x, y);
        }
    }
}

void draw_staff(common::Image& image, int top = kStaffTop) {
    for (int line = 0; line < 5; ++line) {
        const int y = top + static_cast<int>(std::lround(line * kDeg));
        for (int x = 0; x < image.width; ++x) {
            plot(image, x, y);
            plot(image, x, y + 1);
        }
    }
}

skeleton::MeasureInput make_crop(common::Image image, int top = kStaffTop) {
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = static_cast<float>(kDeg);
    crop.image = std::move(image);
    for (int line = 0; line < 5; ++line) {
        crop.staff_lines.push_back(static_cast<float>(top) + line * static_cast<float>(kDeg));
    }
    return crop;
}

bool has_head_near(const measure::StaffSymbols& symbols, double cx, double cy,
                   double tolerance = 9.0) {
    for (const measure::NoteHead& head : symbols.noteheads) {
        if (std::hypot(head.cx - cx, head.cy - cy) <= tolerance) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("head scan: 粘连符尾/连音弧的实心符头仍能检出", "[measure][staff][rescue]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 70.0;
    const double cy = kStaffTop + 2 * kDeg + 10.0; // 谱线间
    fill_ellipse(image, cx, cy, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    // 粘连：符干 + 符尾弧贴着符头外侧，把模板 NCC 推到 0.72 以下（真实失败模式）。
    for (int y = static_cast<int>(cy) - 30; y <= static_cast<int>(cy) + 6; ++y) {
        for (int dx = -2; dx <= 1; ++dx) {
            plot(image, static_cast<int>(cx) + dx - 4, y);
        }
    }
    for (int t = 0; t <= 40; ++t) {
        const double angle = 200.0 + t * 3.5;
        const double rad = angle * 3.14159265358979323846 / 180.0;
        for (int thick = 0; thick < 3; ++thick) {
            plot(image, static_cast<int>(cx + (16 - thick) * std::cos(rad)),
                 static_cast<int>(cy - 20 + (25 - thick) * std::sin(rad)));
        }
    }
    const measure::Result<measure::StaffSymbols> read =
        measure::read_staff_symbols(make_crop(std::move(image)), measure::StaffSymbolOptions{});
    REQUIRE(read);
    CHECK(has_head_near(read.value(), cx, cy));
    // B6-2：已净删的 head rescue rule_id 不再出现在实际 trace 中（只保留有独立保留贡献者）。
    for (const measure::DecisionTrace& trace : read.value().decision_trace) {
        CHECK(trace.rule_id != "head.rescue.solid_wzncc");
        CHECK(trace.rule_id != "head.rescue.hollow_aspect");
        CHECK(trace.rule_id != "head.rescue.hollow_wzncc");
        CHECK(trace.rule_id != "head.rescue.hollow_geometry_fallback");
    }
}

TEST_CASE("head scan: 离谱线 2.65deg 的高音按 off_staff_max_gap 放行",
          "[measure][staff][offstaff]") {
    // 网格位在谱线上方 3deg；符头偏离最近网格位 0.25deg（超过 0.22deg 的线/间容差），
    // 必须靠 off-staff 容差（0.55deg）才能收。
    common::Image image = blank_image(260);
    const int top = 140;
    draw_staff(image, top);
    const double cx = 200.0;
    const double cy = top - 3.0 * kDeg + 5.0;
    fill_ellipse(image, cx, cy, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    for (int y = static_cast<int>(cy); y <= top + 20; ++y) {
        for (int dx = 0; dx < 2; ++dx) {
            plot(image, static_cast<int>(cx) + 6 + dx, y);
        }
    }
    skeleton::MeasureInput crop = make_crop(std::move(image), top);

    measure::StaffSymbolOptions loose;
    loose.noteheads.off_staff_max_gap_deg = 4.0;
    loose.noteheads.off_staff_min_evidence = 0.0; // 只测 max_gap 门，证据门用专测覆盖
    const measure::Result<measure::StaffSymbols> loose_result =
        measure::read_staff_symbols(crop, loose);
    REQUIRE(loose_result);
    std::string debug;
    for (const measure::Evidence& ev : loose_result.value().evidence) {
        debug += ev.kind + "@" + std::to_string(ev.box.y) + " ";
    }
    for (const measure::NoteHead& head : loose_result.value().noteheads) {
        debug += "H(" + std::to_string(head.cx) + "," + std::to_string(head.cy) + ") ";
    }
    INFO("debug: " + debug);
    CHECK(has_head_near(loose_result.value(), cx, cy, 3.0));

    measure::StaffSymbolOptions strict;
    strict.noteheads.off_staff_max_gap_deg = 2.5;
    strict.noteheads.off_staff_min_evidence = 0.0;
    const measure::Result<measure::StaffSymbols> rejected =
        measure::read_staff_symbols(crop, strict);
    REQUIRE(rejected);
    CHECK_FALSE(has_head_near(rejected.value(), cx, cy, 3.0));
}

TEST_CASE("head scan: 谱线外（上方延伸音）实心符头仍能检出", "[measure][staff][offstaff]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 200.0;
    const double cy = kStaffTop - 1.5 * kDeg; // 谱表上方 1.5 个谱距（加线上方）
    fill_ellipse(image, cx, cy, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    // 符干向下连到谱表内 + 短横梁：真实高音延伸音的附着形态。
    for (int y = static_cast<int>(cy); y <= kStaffTop + 20; ++y) {
        for (int dx = 0; dx < 2; ++dx) {
            plot(image, static_cast<int>(cx) + 6 + dx, y);
        }
    }
    for (int x = static_cast<int>(cx) + 6; x <= static_cast<int>(cx) + 26; ++x) {
        for (int dy = 0; dy < 3; ++dy) {
            plot(image, x, static_cast<int>(cy) + 2 + dy);
        }
    }
    const measure::Result<measure::StaffSymbols> read =
        measure::read_staff_symbols(make_crop(std::move(image)), measure::StaffSymbolOptions{});
    REQUIRE(read);
    CHECK(has_head_near(read.value(), cx, cy));
}

TEST_CASE("head scan: 16 分休止钩形不被实心救援误判成符头", "[measure][staff][rescue]") {
    common::Image image = blank_image();
    draw_staff(image);
    const int top = kStaffTop + 5;
    // 斜干 + 两段弯钩：形态与符头不同，不能进符头结果。
    for (int y = top; y <= top + 26; ++y) {
        for (int dx = 0; dx < 3; ++dx) {
            plot(image, 150 - (y - top) * 2 / 3 - dx, y);
        }
    }
    for (int t = 0; t <= 30; ++t) {
        const double angle = 180.0 + t * 5.0;
        const double rad = angle * 3.14159265358979323846 / 180.0;
        plot(image, static_cast<int>(147 + 12 * std::cos(rad)),
             static_cast<int>(top + 8 + 6 * std::sin(rad)));
        plot(image, static_cast<int>(140 + 12 * std::cos(rad)),
             static_cast<int>(top + 22 + 6 * std::sin(rad)));
    }
    const measure::Result<measure::StaffSymbols> read =
        measure::read_staff_symbols(make_crop(std::move(image)), measure::StaffSymbolOptions{});
    REQUIRE(read);
    CHECK_FALSE(has_head_near(read.value(), 141.0, top + 15.0));
}

TEST_CASE("head scan: 粗环二分音符仍能检出", "[measure][staff][hollow]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 90.0;
    const double cy = kStaffTop + 2 * kDeg + 10.0;
    // 真实视频帧里的二分音符环比模板更粗（内/外半轴比约 0.56），洞占比只有约 0.31；
    // 旧下限 0.35 会把整类粗环二分漏掉。
    fill_ellipse(image, cx, cy, 0.70 * kDeg, 0.70 * kDeg * 0.60, -35.0, true, 0.56);
    for (int y = static_cast<int>(cy) - 4; y <= static_cast<int>(cy) + 30; ++y) {
        plot(image, static_cast<int>(cx) + 11, y);
    }
    const measure::Result<measure::StaffSymbols> read =
        measure::read_staff_symbols(make_crop(std::move(image)), measure::StaffSymbolOptions{});
    REQUIRE(read);
    CHECK(has_head_near(read.value(), cx, cy));
}

TEST_CASE("head scan: 洞被斜线切成两块时按两块面积之和验收", "[measure][staff][hollow]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 190.0;
    const double cy = kStaffTop + 2 * kDeg + 10.0;
    fill_ellipse(image, cx, cy, 0.70 * kDeg, 0.70 * kDeg * 0.60, -35.0, true, 0.52);
    // 斜线把洞分成两块，但两端停在墨环内、不切断外环；只取最大洞时低于空心下限，
    // 两块之和才够。
    for (int t = -10; t <= 10; ++t) {
        plot(image, static_cast<int>(cx) + t, static_cast<int>(cy) + t * 7 / 20);
    }
    const measure::Result<measure::StaffSymbols> read =
        measure::read_staff_symbols(make_crop(std::move(image)), measure::StaffSymbolOptions{});
    REQUIRE(read);
    CHECK(has_head_near(read.value(), cx, cy));
}

TEST_CASE("head scan: 视频全音符环按几何兜底，不靠降低空心 NCC 门", "[measure][staff][whole]") {
    using headscan::HeadRule;
    headscan::HeadObservation whole;
    whole.group = headscan::TemplateGroup::kHollowLarge;
    whole.hollow_family = true;
    whole.raw_ncc = 0.45; // 低于空心族硬门 0.55，走 hollow_gate + whole_note_geometry 救援
    whole.measured_width = 41;
    whole.measured_height = 22;
    whole.coverage = 0.924;
    whole.hole_ratio = 0.21;
    whole.hole_stats.aspect = 1.88;
    whole.hole_stats.circularity = 0.70;
    whole.hole_stats.centroid_offset = 3.9;
    const auto passes = [](const headscan::HeadObservation& obs) {
        return headscan::evaluate_head(obs, measure::StaffSymbolOptions{}.noteheads);
    };
    headscan::HeadDecision ok = passes(whole);
    CHECK(ok.accepted);
    CHECK(ok.rescued);
    CHECK(ok.hollow);
    CHECK(std::string(ok.rule_id) == "head.rescue.whole_note_geometry");
    CHECK(ok.checks[static_cast<std::size_t>(HeadRule::kWholeNoteGeometry)].passed);

    whole.hole_stats.circularity = 0.40; // 梁间白隙的近条状洞
    headscan::HeadDecision bad_hole = passes(whole);
    CHECK_FALSE(bad_hole.accepted);
    CHECK(std::string(bad_hole.rule_id) == "head.rescue.whole_note_geometry");
    CHECK(std::string(bad_hole.reason) == "whole_note_geometry_failed");
    whole.hole_stats.circularity = 0.70;
    whole.measured_width = 20; // 洞心偏移超过 0.1 个头宽
    whole.hole_stats.centroid_offset = 4.0;
    CHECK_FALSE(passes(whole).accepted);

    whole.measured_width = 41;
    whole.hole_stats.centroid_offset = 0.5;
    whole.group = headscan::TemplateGroup::kHollowSmall;
    CHECK_FALSE(passes(whole).accepted);
}

TEST_CASE("head scan: 去重淘汰的救援候选不留 accepted notehead_score 证据",
          "[measure][staff][rescue][evidence]") {
    // 两个同位置救援候选；低分者被 dedup 淘汰，其 notehead_score 不应继续进 audit mask。
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = static_cast<float>(kDeg);
    crop.image = blank_image();
    crop.staff_lines = {60.0f, 80.0f, 100.0f, 120.0f, 140.0f};
    const cv::Mat ink_full = cv::Mat::zeros(crop.image.height, crop.image.width, CV_32F);
    staff::NoteGrid grid;
    grid.y = {100.0f};
    grid.steps = {0};
    auto make_raw = [](int box_x, double circularity) {
        headscan::RawNoteHead raw;
        raw.box = common::Rect{box_x, 95, 10, 10};
        raw.cx = 45.0f;
        raw.cy = 100.0f;
        raw.circularity = circularity;
        raw.width_deg = 0.5;
        raw.height_deg = 0.5;
        raw.aspect = 1.0;
        raw.raw_ncc = 0.6;
        raw.weighted_ncc = 0.9;
        raw.rescued = true;
        return raw;
    };
    std::vector<headscan::RawNoteHead> raw;
    raw.push_back(make_raw(40, 0.9)); // 高分候选保留
    raw.push_back(make_raw(39, 0.4)); // 同位置低分候选被 dedup 淘汰
    measure::StaffSymbols result;
    const std::vector<measure::NoteHead> heads = staff::refine_noteheads(
        crop, kDeg, ink_full, raw, grid, measure::StaffSymbolOptions{}, result);
    REQUIRE(heads.size() == 1);
    // refine_noteheads 按契约把结果 move 给返回值，result.noteheads 为移出后状态；
    // 调用方读返回值，不读 result.noteheads。这里只断言 accepted 证据与返回值。
    REQUIRE(result.evidence.size() == 1);
    CHECK(result.evidence[0].kind == "notehead_score");
    CHECK(result.evidence[0].box.x == 40);
}

namespace {

headscan::RawNoteHead raw_box(int x, int y, int width, int height, double deg) {
    headscan::RawNoteHead raw;
    raw.box = common::Rect{x, y, width, height};
    raw.cx = static_cast<float>(x) + width / 2.0f;
    raw.cy = static_cast<float>(y) + height / 2.0f;
    raw.width_deg = width / deg;
    raw.height_deg = height / deg;
    raw.aspect = std::max(raw.width_deg, raw.height_deg) / std::min(raw.width_deg, raw.height_deg);
    raw.circularity = 0.9;
    raw.raw_ncc = 0.9;
    raw.fill_kind = measure::NoteHeadFill::kFilled;
    return raw;
}

void fill_ink(cv::Mat& ink, int x0, int y0, int width, int height) {
    for (int y = y0; y < y0 + height && y < ink.rows; ++y) {
        for (int x = x0; x < x0 + width && x < ink.cols; ++x) {
            ink.at<float>(y, x) = 1.0f;
        }
    }
}

} // namespace

TEST_CASE("head scan: 顶缘梁残片按 deg 距离过滤（旧 0.20*height 比例会漏）",
          "[measure][staff][topedge]") {
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = static_cast<float>(kDeg);
    crop.image = blank_image(); // 280x190；旧门 0.20*190=38px，新门 3.3*20=66px
    crop.staff_lines = {60.0f, 80.0f, 100.0f, 120.0f, 140.0f};
    // 谱表上方、距裁片顶 2.2deg 的扁梁残片：候选框 36x36 先通过预门（高 1.8deg），
    // refine 收紧成 24x12（1.2deg x 0.6deg，aspect 2.0）落在 y=44（旧比例门 44>=38 会漏）。
    cv::Mat ink = cv::Mat::zeros(crop.image.height, crop.image.width, CV_32F);
    fill_ink(ink, 40, 44, 24, 12);
    const staff::NoteGrid grid = staff::build_note_grid(crop.staff_lines, kDeg, crop.image.height);
    measure::StaffSymbols result;
    const auto heads = staff::refine_noteheads(crop, kDeg, ink, {raw_box(32, 32, 36, 36, kDeg)},
                                               grid, measure::StaffSymbolOptions{}, result);
    CHECK(heads.empty());
    REQUIRE(result.evidence.size() == 1);
    CHECK(result.evidence[0].kind == "notehead_top_edge_fragment");
    CHECK(result.evidence[0].box.x == 40);
    CHECK(result.evidence[0].box.y == 44);
    CHECK(result.evidence[0].box.width == 24);
    CHECK(result.evidence[0].box.height == 12);
    CHECK(static_cast<int>(0.20 * crop.image.height) == 38);
}

TEST_CASE("head scan: 顶缘 deg 门不误杀近顶真实高音与远离顶缘的扁形", "[measure][staff][topedge]") {
    SECTION("谱表上方第一个加线的真实高音（高 1.1deg）保留") {
        skeleton::MeasureInput crop;
        crop.index = 1;
        crop.deg = static_cast<float>(kDeg);
        crop.image = blank_image();
        crop.staff_lines = {60.0f, 80.0f, 100.0f, 120.0f, 140.0f};
        // 网格 y=40 是谱表上方第一条加线；符头 26x22=1.3deg x 1.1deg，不满足高<0.80deg。
        cv::Mat ink = cv::Mat::zeros(crop.image.height, crop.image.width, CV_32F);
        fill_ink(ink, 87, 29, 26, 22);
        const staff::NoteGrid grid =
            staff::build_note_grid(crop.staff_lines, kDeg, crop.image.height);
        measure::StaffSymbols result;
        const auto heads = staff::refine_noteheads(crop, kDeg, ink, {raw_box(82, 22, 36, 36, kDeg)},
                                                   grid, measure::StaffSymbolOptions{}, result);
        REQUIRE(heads.size() == 1);
        CHECK(heads[0].box.y == 29);
        CHECK(heads[0].box.height == 22);
        for (const measure::Evidence& evidence : result.evidence) {
            CHECK(evidence.kind != "notehead_top_edge_fragment");
        }
    }
    SECTION("谱表上方但远离裁片顶（4.15deg）的扁形不被顶缘门过滤") {
        skeleton::MeasureInput crop;
        crop.index = 1;
        crop.deg = static_cast<float>(kDeg);
        crop.image = blank_image(240);
        crop.staff_lines = {120.0f, 140.0f, 160.0f, 180.0f, 200.0f};
        // 同为 24x12 扁形，但墨盒 y=104 距裁片顶 5.2deg，超出 3.3deg 顶边界带。
        cv::Mat ink = cv::Mat::zeros(crop.image.height, crop.image.width, CV_32F);
        fill_ink(ink, 88, 104, 24, 12);
        const staff::NoteGrid grid =
            staff::build_note_grid(crop.staff_lines, kDeg, crop.image.height);
        measure::StaffSymbols result;
        const auto heads = staff::refine_noteheads(crop, kDeg, ink, {raw_box(82, 92, 36, 36, kDeg)},
                                                   grid, measure::StaffSymbolOptions{}, result);
        REQUIRE(heads.size() == 1);
        CHECK(heads[0].box.y == 104);
        for (const measure::Evidence& evidence : result.evidence) {
            CHECK(evidence.kind != "notehead_top_edge_fragment");
        }
    }
}
