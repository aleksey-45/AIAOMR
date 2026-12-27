// 符头扫描/扩展检查 e2e 回归：实心符头与符尾/连音弧粘连时模板 NCC 掉到 0.72 以下、全音符环
// NCC 只有 0.45 左右，旧实现会整行/整格漏掉（da_shi V 行模式页 cell18/96/25/52/53）。这里用
// 合成五线带回归“粘连实心头/粗环二分/拆洞全音符仍能检出、休止钩不被误判”，并覆盖
// off-staff 放行与顶缘过滤。决策表规则行（whole_note_geometry/dedup 证据）见 test_head_decision。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../staff/head/head_templates.hpp"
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
            if (ring_only && outer < inner_ratio * inner_ratio) {
                continue;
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

// 垂直符干（2px 宽）+ 可选短横梁：真实高音延伸音的附着形态。
void draw_stem(common::Image& image, double cx, double from_y, int to_y) {
    for (int y = static_cast<int>(from_y); y <= to_y; ++y) {
        for (int dx = 0; dx < 2; ++dx) {
            plot(image, static_cast<int>(cx) + 6 + dx, y);
        }
    }
}

skeleton::MeasureInput base_crop(int height, int top) {
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = static_cast<float>(kDeg);
    crop.image = blank_image(height);
    for (int line = 0; line < 5; ++line) {
        crop.staff_lines.push_back(static_cast<float>(top) + line * static_cast<float>(kDeg));
    }
    return crop;
}

skeleton::MeasureInput make_crop(common::Image image, int top = kStaffTop) {
    skeleton::MeasureInput crop = base_crop(image.height, top);
    crop.image = std::move(image);
    return crop;
}

measure::Result<measure::StaffSymbols> read_symbols(common::Image image, int top = kStaffTop) {
    return measure::read_staff_symbols(make_crop(std::move(image), top),
                                       measure::StaffSymbolOptions{});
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

TEST_CASE("head scan: 粘连符尾/连音弧的实心符头仍能检出", "[measure][staff][checks]") {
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
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    CHECK(has_head_near(read.value(), cx, cy));
}

TEST_CASE("head scan: 谱线外/离谱线高音按 off-staff 容差与 max_gap 放行",
          "[measure][staff][offstaff]") {
    SECTION("离谱线 2.65deg：loose 放行 / strict 拒绝") {
        // 网格位在谱线上方 3deg；符头偏离最近网格位 0.25deg（超过 0.22deg 的线/间容差），
        // 必须靠 off-staff 容差（0.55deg）才能收。
        common::Image image = blank_image(260);
        const int top = 140;
        draw_staff(image, top);
        const double cx = 200.0;
        const double cy = top - 3.0 * kDeg + 5.0;
        fill_ellipse(image, cx, cy, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
        draw_stem(image, cx, cy, top + 20);
        const skeleton::MeasureInput crop = make_crop(std::move(image), top);

        measure::StaffSymbolOptions loose;
        loose.noteheads.off_staff_max_gap_deg = 4.0;
        loose.noteheads.off_staff_min_evidence = 0.0; // 只测 max_gap 门，证据门用专测覆盖
        const auto loose_result = measure::read_staff_symbols(crop, loose);
        REQUIRE(loose_result);
        CHECK(has_head_near(loose_result.value(), cx, cy, 3.0));

        measure::StaffSymbolOptions strict;
        strict.noteheads.off_staff_max_gap_deg = 2.5;
        strict.noteheads.off_staff_min_evidence = 0.0;
        const auto rejected = measure::read_staff_symbols(crop, strict);
        REQUIRE(rejected);
        CHECK_FALSE(has_head_near(rejected.value(), cx, cy, 3.0));
    }
    SECTION("谱线外上方延伸音（默认选项）实心符头仍能检出") {
        common::Image image = blank_image();
        draw_staff(image);
        const double cx = 200.0;
        const double cy = kStaffTop - 1.5 * kDeg; // 谱表上方 1.5 个谱距（加线上方）
        fill_ellipse(image, cx, cy, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
        // 符干向下连到谱表内 + 短横梁：真实高音延伸音的附着形态。
        draw_stem(image, cx, cy, kStaffTop + 20);
        for (int x = static_cast<int>(cx) + 6; x <= static_cast<int>(cx) + 26; ++x) {
            for (int dy = 0; dy < 3; ++dy) {
                plot(image, x, static_cast<int>(cy) + 2 + dy);
            }
        }
        const auto read = read_symbols(std::move(image));
        REQUIRE(read);
        CHECK(has_head_near(read.value(), cx, cy));
    }
}

TEST_CASE("head scan: 16 分休止钩形不被实心扩展检查误判成符头", "[measure][staff][checks]") {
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
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    CHECK_FALSE(has_head_near(read.value(), 141.0, top + 15.0));
}

TEST_CASE("head scan: 粗环二分与拆洞全音符仍能检出", "[measure][staff][hollow]") {
    // 合成环按 BLSME 二分原型外轮廓（比旧扁椭圆更圆、倾角更缓）；旧扁环与 BLSME mean
    // 原型 NCC 只有 ~0.51–0.73，不代表真实字形。
    SECTION("粗环二分：内/外半轴比约 0.56、洞占比约 0.38") {
        common::Image image = blank_image();
        draw_staff(image);
        const double cx = 90.0;
        const double cy = kStaffTop + 2 * kDeg + 10.0;
        fill_ellipse(image, cx, cy, 0.70 * kDeg, 0.47 * kDeg, -25.0, true, 0.56);
        for (int y = static_cast<int>(cy) - 4; y <= static_cast<int>(cy) + 30; ++y) {
            plot(image, static_cast<int>(cx) + 10, y);
        }
        const auto read = read_symbols(std::move(image));
        REQUIRE(read);
        CHECK(has_head_near(read.value(), cx, cy));
    }
    SECTION("洞被斜线切成两块：两端停在墨环内，按两块面积之和验收") {
        common::Image image = blank_image();
        draw_staff(image);
        const double cx = 190.0;
        const double cy = kStaffTop + 2 * kDeg + 10.0;
        fill_ellipse(image, cx, cy, 0.70 * kDeg, 0.47 * kDeg, -25.0, true, 0.56);
        for (int t = -10; t <= 10; ++t) {
            plot(image, static_cast<int>(cx) + t, static_cast<int>(cy) + t * 7 / 20);
        }
        const auto read = read_symbols(std::move(image));
        REQUIRE(read);
        CHECK(has_head_near(read.value(), cx, cy));
    }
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

TEST_CASE("head scan: 顶缘 deg 门只滤顶缘梁残片，不误杀真实高音与远顶扁形",
          "[measure][staff][topedge]") {
    struct TopEdgeCase {
        const char* name;
        int height;
        int staff_top;
        int ink_x, ink_y, ink_w, ink_h;
        int raw_x, raw_y;
        bool keep;
    };
    const TopEdgeCase cases[] = {
        // 旧门 0.20*height=38px 会漏；新门 3.3*deg=66px 命中（残片墨盒 y=44 距裁片顶 2.2deg）。
        {"顶缘梁残片按 deg 距离过滤", 190, 60, 40, 44, 24, 12, 32, 32, false},
        // 网格 y=40 是谱表上方第一条加线；符头 26x22=1.3deg x 1.1deg，不满足高<0.80deg。
        {"谱表上方第一个加线的真实高音（高 1.1deg）保留", 190, 60, 87, 29, 26, 22, 82, 22, true},
        // 同为 24x12 扁形，但墨盒 y=104 距裁片顶 5.2deg，超出 3.3deg 顶边界带。
        {"谱表上方但远离裁片顶（4.15deg）的扁形不被过滤", 240, 120, 88, 104, 24, 12, 82, 92, true},
    };
    for (const TopEdgeCase& c : cases) {
        INFO(c.name);
        skeleton::MeasureInput crop = base_crop(c.height, c.staff_top);
        cv::Mat ink = cv::Mat::zeros(crop.image.height, crop.image.width, CV_32F);
        fill_ink(ink, c.ink_x, c.ink_y, c.ink_w, c.ink_h);
        const staff::NoteGrid grid =
            staff::build_note_grid(crop.staff_lines, kDeg, crop.image.height);
        measure::StaffSymbols result;
        const auto heads = staff::refine_noteheads(crop, kDeg, ink, ink, cv::Mat(),
                                                   {raw_box(c.raw_x, c.raw_y, 36, 36, kDeg)}, grid,
                                                   measure::StaffSymbolOptions{}, result);
        if (c.keep) {
            REQUIRE(heads.size() == 1);
            CHECK(heads[0].box.y == c.ink_y);
            CHECK(heads[0].box.height == c.ink_h);
            for (const measure::Evidence& evidence : result.evidence) {
                CHECK(evidence.kind != "notehead_top_edge_fragment");
            }
        } else {
            CHECK(heads.empty());
            REQUIRE(result.evidence.size() == 1);
            CHECK(result.evidence[0].kind == "notehead_top_edge_fragment");
            CHECK(result.evidence[0].box.x == c.ink_x);
            CHECK(result.evidence[0].box.y == c.ink_y);
            CHECK(result.evidence[0].box.width == c.ink_w);
            CHECK(result.evidence[0].box.height == c.ink_h);
        }
    }
}

TEST_CASE("head templates: 6 BLSME 原型/3 proposal 与产品类 frame 契约",
          "[measure][staff][checks]") {
    const std::vector<headscan::HeadTemplate>& templates = headscan::templates_for_deg(20.0);
    REQUIRE(templates.size() == 6);
    struct Expected {
        int group;
        bool hollow;
        float width;
        float height;
        float angle;
        int cols;
        int rows;
    };
    // 偶数下标=proposal（solid0/half0/whole0），相邻两个=verifier；frame 按类共享（产品值）。
    const Expected expected[] = {
        {0, false, 1.32f, 0.84f, -35.0f, 27, 23}, // solid0
        {0, false, 1.32f, 0.84f, -35.0f, 31, 23}, // solid1
        {1, true, 1.32f, 0.96f, -35.0f, 28, 23},  // half0
        {1, true, 1.32f, 0.96f, -35.0f, 31, 24},  // half1
        {2, true, 1.624f, 1.072f, 0.0f, 37, 23},  // whole0
        {2, true, 1.624f, 1.072f, 0.0f, 32, 24},  // whole1
    };
    for (std::size_t index = 0; index < templates.size(); ++index) {
        INFO("prototype " << index);
        const headscan::HeadTemplate& head_template = templates[index];
        CHECK(static_cast<int>(head_template.group) == expected[index].group);
        CHECK(head_template.hollow_family == expected[index].hollow);
        CHECK(head_template.frame.width_deg == Catch::Approx(expected[index].width));
        CHECK(head_template.frame.height_deg == Catch::Approx(expected[index].height));
        CHECK(head_template.frame.angle_deg == Catch::Approx(expected[index].angle));
        CHECK(head_template.image.cols == expected[index].cols);
        CHECK(head_template.image.rows == expected[index].rows);
        CHECK_FALSE(head_template.weight.empty());
    }
    for (std::size_t pair = 0; pair < 3; ++pair) {
        const headscan::HeadTemplate& first = templates[pair * 2];
        const headscan::HeadTemplate& second = templates[pair * 2 + 1];
        CHECK(first.frame.width_deg == second.frame.width_deg);
        CHECK(first.frame.height_deg == second.frame.height_deg);
        CHECK(first.frame.angle_deg == second.frame.angle_deg);
    }
}

// 紧邻叠置和弦（真实裁片 tempruyuan M36 top）：前 4 个和弦的 3 个符头按一个谱距 30px 竖排，
// 中间头的外圈白环被上下邻头占满（ring≈0.51–0.54 < 0.55），旧实现 raw/interior/shape 都过却
// 因 ring_gate_failed 只检到 top+bottom（20 头）。已接受邻头椭圆进白环豁免后重核 → 24 头。
TEST_CASE("head scan: 紧邻三音和弦中间符头不被外圈白环误拒（tempruyuan M36）",
          "[measure][staff][head][chord]") {
    auto decoded =
        common::decode_image(std::filesystem::path(__FILE__).parent_path().parent_path() /
                             "fixtures" / "tempruyuan_m36_tight_chords.staff.png");
    REQUIRE(decoded.ok());
    skeleton::MeasureInput crop;
    crop.index = 36;
    crop.deg = 30.0f;
    crop.image = decoded.take();
    crop.staff_lines = {95.0f, 125.0f, 155.0f, 186.0f, 216.0f};
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    // 多检/少检都失败：24 = 前 4 个和弦各 3 头 + 后 4 个和弦各 3 头。
    REQUIRE(symbols.noteheads.size() == 24);
    for (const double cx : {84.0, 253.0, 422.0, 590.0}) {
        CHECK(has_head_near(symbols, cx, 187.0, 3.0));
    }
    for (const double cx : {758.0, 926.0, 1095.0, 1263.0}) {
        CHECK(has_head_near(symbols, cx, 171.0, 3.0));
    }
    REQUIRE(symbols.stems.size() == 8);
    for (const measure::Stem& stem : symbols.stems) {
        CHECK(stem.notehead_indices.size() == 3);
    }
    for (const measure::NoteHead& head : symbols.noteheads) {
        CHECK(head.fill == measure::NoteHeadFill::kFilled);
    }
    CHECK(symbols.beams.size() == 2);
    CHECK(symbols.flags.empty());
    CHECK(symbols.dots.empty());
    CHECK(symbols.accidentals.empty());
}

// 无夹心负例：上下两头隔两个谱距（中间没有符头墨迹），邻头白环豁免不得凭空造出中间头。
TEST_CASE("head scan: 无夹心的两音紧邻和弦不凭空多检出中间头", "[measure][staff][head][chord]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 90.0;
    const double top = kStaffTop + 2 * kDeg;
    const double bottom = kStaffTop + 4 * kDeg;
    fill_ellipse(image, cx, top, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    fill_ellipse(image, cx, bottom, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    // 同列符干：与真实叠置和弦形态一致，但中间行没有符头墨迹。
    for (int y = static_cast<int>(top) - 26; y <= static_cast<int>(bottom) + 6; ++y) {
        plot(image, static_cast<int>(cx) + 15, y);
        plot(image, static_cast<int>(cx) + 16, y);
    }
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    CHECK(read.value().noteheads.size() == 2);
    CHECK_FALSE(has_head_near(read.value(), cx, (top + bottom) / 2.0, 4.0));
}

// 叠置和弦连音弧（真实裁片 tempruyuan M42 top）：弧端点同时贴着 top 与 middle 两个符头时
// 两端代价并列；旧逻辑按歧义丢弃 tie。等代价读法里唯一“同音高且相邻”的对优先 → tie 恢复。
TEST_CASE("connector: 叠置和弦弧端点等代价歧义时同音高 tie 不丢（tempruyuan M42）",
          "[measure][staff][head][connector]") {
    auto decoded =
        common::decode_image(std::filesystem::path(__FILE__).parent_path().parent_path() /
                             "fixtures" / "tempruyuan_m42_stacked_ties.staff.png");
    REQUIRE(decoded.ok());
    skeleton::MeasureInput crop;
    crop.index = 42;
    crop.deg = 30.0f;
    crop.image = decoded.take();
    crop.staff_lines = {95.0f, 125.0f, 156.0f, 186.0f, 216.0f};
    const auto read = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
    REQUIRE(read);
    const measure::StaffSymbols& symbols = read.value();
    REQUIRE(symbols.noteheads.size() == 16);
    REQUIRE(symbols.connectors.size() == 1);
    const measure::ConnectorMark& tie = symbols.connectors.front();
    CHECK(tie.kind == "tie");
    REQUIRE(tie.from_head >= 0);
    REQUIRE(tie.to_head >= 0);
    const measure::NoteHead& left = symbols.noteheads[static_cast<std::size_t>(tie.from_head)];
    const measure::NoteHead& right = symbols.noteheads[static_cast<std::size_t>(tie.to_head)];
    // 弧连的是上声部同音高两头（cy≈126.5）；不是跨音高的 top→middle 误配。
    CHECK(left.cy == Catch::Approx(126.5).margin(2.0));
    CHECK(right.cy == Catch::Approx(126.5).margin(2.0));
    CHECK(left.cx == Catch::Approx(244.0).margin(3.0));
    CHECK(right.cx == Catch::Approx(329.0).margin(3.0));
    CHECK(tie.box.x == 267);
    CHECK(tie.box.y == 131);
}

// 和弦成员侧白放宽的负例：上下两个已接受实心头之间夹的是**粗黑块**（梁端/黑块，无符头
// 形状/内部墨/相关证据），即使有“上下夹住”的结构证据也不得收成中间头。
TEST_CASE("head scan: 两音夹粗黑块不按和弦成员收成中间头", "[measure][staff][head][chord]") {
    common::Image image = blank_image();
    draw_staff(image);
    const double cx = 90.0;
    fill_ellipse(image, cx, 90.0, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    fill_ellipse(image, cx, 130.0, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0, false, 0.0);
    // 中间：粗黑横块（梁端/黑块形态）——不是符头。
    for (int y = 104; y <= 114; ++y) {
        for (int x = 70; x <= 110; ++x) {
            plot(image, x, y);
        }
    }
    draw_stem(image, cx, 74.0, 138);
    const auto read = read_symbols(std::move(image));
    REQUIRE(read);
    CHECK(read.value().noteheads.size() == 2);
    CHECK_FALSE(has_head_near(read.value(), cx, 110.0, 5.0));
}
