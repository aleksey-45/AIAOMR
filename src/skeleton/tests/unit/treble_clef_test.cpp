// T20：高谱号带 gClef 检测（BLSME soft NCC + 谱线 mask）、F 圆点对保留、逐行 deg、
// 模糊/非谱号 unknown、treble 谱号变化与 skeleton.json treble 名称。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../internal/header.hpp"
#include "../../internal/image.hpp"
#include "../../internal/system_detect.hpp"
#include "../support.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

constexpr int kPageWidth = 500;
constexpr int kPageHeight = 360;
constexpr double kCut = 128.0;
constexpr uint8_t kInk = 0;

std::vector<float> treble_lines() {
    return {70.0f, 86.0f, 102.0f, 118.0f, 134.0f}; // deg 16
}

std::vector<float> bass_lines() {
    return {200.0f, 219.0f, 238.0f, 257.0f, 276.0f}; // deg 19
}

std::vector<float> tab_lines() {
    return {330.0f, 350.0f, 370.0f, 390.0f};
}

void draw_staff(detail::Gray& gray, const std::vector<float>& lines) {
    for (const float line : lines) {
        const int y = static_cast<int>(std::lround(line));
        for (int x = 60; x < 460; ++x) {
            aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
}

// 用 T01 原型（经 T02 重采样）画一个合成谱号：与模板同源，只检验检测/分类链路。
void draw_clef(detail::Gray& gray, const common::glyph_match::SoftTemplate& tmpl, int x0, int y0,
               int width, int height, int max_columns = -1) {
    const common::glyph_match::SoftTemplate scaled =
        common::glyph_match::resample_soft_template(tmpl, width, height);
    for (int row = 0; row < scaled.height; ++row) {
        for (int column = 0; column < scaled.width; ++column) {
            if (max_columns > 0 && column >= max_columns) {
                continue;
            }
            if (scaled.at(column, row) >= 0.5f) {
                aiaomr::skeleton::test_support::plot(gray, x0 + column, y0 + row, kInk);
            }
        }
    }
}

struct DrawnClef {
    int x0{0};
    int y0{0};
    int width{0};
    int height{0};
};

DrawnClef draw_treble(detail::Gray& gray, const std::vector<float>& lines, int x0) {
    const double deg = (lines.back() - lines.front()) / 4.0;
    const int width = static_cast<int>(std::lround(2.661 * deg));
    const int height = static_cast<int>(std::lround(7.198 * deg));
    const double mid = (lines.front() + lines.back()) / 2.0;
    const int y0 = static_cast<int>(std::lround(mid - height / 2.0));
    draw_clef(gray, common::glyph_match::clef_acc_soft_prototypes()[0], x0, y0, width, height);
    return DrawnClef{x0, y0, width, height};
}

DrawnClef draw_bass(detail::Gray& gray, const std::vector<float>& lines, int x0, bool with_dots) {
    const double deg = (lines.back() - lines.front()) / 4.0;
    const int width = static_cast<int>(std::lround(2.776 * deg));
    const int height = static_cast<int>(std::lround(3.471 * deg));
    const double mid = (lines.front() + lines.back()) / 2.0;
    const int y0 = static_cast<int>(std::lround(mid - height / 2.0));
    // T01 的 fClef 原型本身包含 F 圆点对（SMuFL fClef）；“缺圆点”用例只画 body（原型列
    // <42/53 是谱号本体，44..50 是两枚圆点），验证无圆点时不会被模板猜成 bass。
    draw_clef(gray, common::glyph_match::clef_acc_soft_prototypes()[2], x0, y0, width, height,
              with_dots ? -1 : 42);
    if (with_dots) {
        // F 圆点对：F 线（自上第 2 条）上下两个间各一枚圆点，右缘进 clef_dot_reach_deg。
        const int center_x = x0 + width + 7;
        const int centers_y[2] = {static_cast<int>(std::lround((lines[0] + lines[1]) / 2.0)),
                                  static_cast<int>(std::lround((lines[1] + lines[2]) / 2.0))};
        for (const int center_y : centers_y) {
            for (int dy = -4; dy <= 4; ++dy) {
                for (int dx = -4; dx <= 4; ++dx) {
                    if (dx * dx + dy * dy <= 16) {
                        aiaomr::skeleton::test_support::plot(gray, center_x + dx, center_y + dy,
                                                             kInk);
                    }
                }
            }
        }
    }
    return DrawnClef{x0, y0, width, height};
}

detail::SystemCore make_core(std::vector<std::vector<float>> staff_rows, float system_deg,
                             std::vector<common::RowKind> kinds = {}) {
    detail::SystemCore core;
    core.deg = system_deg;
    core.staff_lines = staff_rows.front();
    for (std::size_t index = 0; index < staff_rows.size(); ++index) {
        skeleton::SystemRow row;
        row.kind = index < kinds.size() ? kinds[index] : common::RowKind::kStaff;
        row.lines = std::move(staff_rows[index]);
        core.rows.push_back(std::move(row));
    }
    return core;
}

bool has_warning(const detail::SystemHeader& header, const char* code) {
    return std::any_of(
        header.warnings.begin(), header.warnings.end(),
        [code](const skeleton::SkeletonWarning& warning) { return warning.code == code; });
}

} // namespace

TEST_CASE("T20: treble clef 由高谱号带 soft NCC 检出（bass 圆点路径不参与）",
          "[skeleton][meta][clef]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> lines = treble_lines();
    draw_staff(gray, lines);
    const DrawnClef drawn = draw_treble(gray, lines, 68);
    detail::SystemCore core = make_core({lines}, 16.0f);

    const detail::SystemHeader header =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    CHECK(row.clef == skeleton::Clef::kTreble);
    CHECK(row.clef_explicit);
    CHECK_FALSE(has_warning(header, "clef_dots_missing"));
    CHECK_FALSE(has_warning(header, "clef_not_found"));
    // 候选框是“谱线行 mask 后仍可见的墨迹”列 run：原型最外列若只在谱线上有墨，会内缩 1–2px。
    CHECK(row.clef_box.x >= drawn.x0 - 1);
    CHECK(row.clef_box.x <= drawn.x0 + 2);
    CHECK(row.clef_box.y == drawn.y0);
    CHECK(row.clef_box.height == drawn.height);
    CHECK(row.clef_box.x1() >= drawn.x0 + drawn.width - 2);
    CHECK(row.clef_box.x1() <= drawn.x0 + drawn.width + 1);
    CHECK(row.clef_key_right == row.clef_box.x1());
    CHECK(row.clef_key_right > 0);
}

TEST_CASE("T20: F 圆点对仍是 bass 的确认条件；缺圆点/非谱号字形保持 unknown",
          "[skeleton][meta][clef]") {
    SECTION("bass + 圆点对") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        const std::vector<float> lines = bass_lines();
        draw_staff(gray, lines);
        draw_bass(gray, lines, 68, /*with_dots=*/true);
        detail::SystemCore core = make_core({lines}, 19.0f);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        CHECK(header.rows.front().clef == skeleton::Clef::kBass);
        CHECK(header.rows.front().clef_explicit);
        CHECK_FALSE(has_warning(header, "clef_dots_missing"));
        CHECK(header.rows.front().clef_box.x1() > 120); // box 包住圆点
    }
    SECTION("bass 字形但无圆点 → unknown（不因模板像 bass 就猜）") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        const std::vector<float> lines = bass_lines();
        draw_staff(gray, lines);
        draw_bass(gray, lines, 68, /*with_dots=*/false);
        detail::SystemCore core = make_core({lines}, 19.0f);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        CHECK(header.rows.front().clef == skeleton::Clef::kUnknown);
        CHECK_FALSE(header.rows.front().clef_explicit);
        CHECK(has_warning(header, "clef_dots_missing"));
    }
    SECTION("非谱号字形 → unknown，且保留原 warning") {
        detail::Gray gray =
            aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
        const std::vector<float> lines = treble_lines();
        draw_staff(gray, lines);
        // 与 gClef 同尺寸的实心矩形：过几何门但模板分不过门。
        for (int y = 45; y < 160; ++y) {
            for (int x = 68; x < 111; ++x) {
                aiaomr::skeleton::test_support::plot(gray, x, y, kInk);
            }
        }
        detail::SystemCore core = make_core({lines}, 16.0f);
        const detail::SystemHeader header =
            detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
        REQUIRE(header.rows.size() == 1);
        CHECK(header.rows.front().clef == skeleton::Clef::kUnknown);
        CHECK_FALSE(header.rows.front().clef_explicit);
        CHECK(has_warning(header, "clef_dots_missing"));
    }
}

TEST_CASE("T20: 多 staff 系统按行线距（treble 19 / bass 13）分别读谱号", "[skeleton][meta][clef]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> treble = {70.0f, 89.0f, 108.0f, 127.0f, 146.0f}; // deg 19
    const std::vector<float> bass = {200.0f, 213.0f, 226.0f, 239.0f, 252.0f}; // deg 13
    const std::vector<float> tab = tab_lines();
    draw_staff(gray, treble);
    draw_staff(gray, bass);
    draw_staff(gray, tab);
    draw_treble(gray, treble, 68);
    draw_bass(gray, bass, 68, /*with_dots=*/true);
    // system.deg 是首行（treble）的 19；bass 行必须用自己的 13：否则 clef 高 45px/19=2.37 < 3.3
    // 被拒。
    detail::SystemCore core =
        make_core({treble, bass, tab}, 19.0f,
                  {common::RowKind::kStaff, common::RowKind::kStaff, common::RowKind::kTab});

    const detail::SystemHeader header =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 2);
    CHECK(header.rows[0].clef == skeleton::Clef::kTreble);
    CHECK(header.rows[0].clef_explicit);
    CHECK(header.rows[1].clef == skeleton::Clef::kBass);
    CHECK(header.rows[1].clef_explicit);
    CHECK(header.rows[1].row_index == 1);
}

TEST_CASE("T20: 谱号变化用同一高谱号带分类器（格首 treble）", "[skeleton][meta][clef]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> lines = treble_lines();
    draw_staff(gray, lines);
    const DrawnClef drawn = draw_treble(gray, lines, 302);
    detail::SystemCore core = make_core({lines}, 16.0f);
    std::vector<common::Rect> boxes;
    boxes.push_back(common::Rect{0, 60, 100, 90});
    boxes.push_back(common::Rect{300, 60, 150, 90});

    const std::vector<std::vector<skeleton::SignatureGlyph>> groups =
        detail::detect_measure_signature_glyphs(gray, core, boxes, kCut,
                                                skeleton::SkeletonThresholds{});
    REQUIRE(groups.size() == 2);
    CHECK(groups[0].empty());
    bool found = false;
    for (const skeleton::SignatureGlyph& glyph : groups[1]) {
        if (glyph.kind == skeleton::SignatureKind::kClef) {
            found = true;
            CHECK(glyph.clef == skeleton::Clef::kTreble);
            CHECK(glyph.box.x >= drawn.x0 - 1);
            CHECK(glyph.box.x <= drawn.x0 + 2);
            CHECK(glyph.box.x1() >= drawn.x0 + drawn.width - 2);
            CHECK(glyph.box.x1() <= drawn.x0 + drawn.width + 1);
            CHECK(glyph.row_index == 0);
        }
    }
    CHECK(found);
}

TEST_CASE("T20: skeleton.json 输出 treble 名称（meta/行/clef_changes）", "[skeleton][meta][clef]") {
    skeleton::SkeletonResult result;
    result.meta.clef = skeleton::Clef::kTreble;
    result.meta.clef_changes.push_back(skeleton::ClefChange{3, skeleton::Clef::kTreble});
    skeleton::SystemLayout layout;
    layout.index = 1;
    skeleton::SystemRow row;
    row.kind = common::RowKind::kStaff;
    row.clef = skeleton::Clef::kTreble;
    row.clef_explicit = true;
    layout.rows.push_back(row);
    result.meta.systems.push_back(layout);

    const common::Json json = skeleton::to_json(result);
    CHECK(json["meta"]["clef"] == "treble");
    CHECK(json["meta"]["clef_changes"][0]["clef"] == "treble");
    CHECK(json["systems"][0]["rows"][0]["clef"] == "treble");
    CHECK(json["systems"][0]["rows"][0]["clef_explicit"] == true);
}

TEST_CASE("T20/T25: treble 后的点状墨迹不让 F 圆点路径抢判成 bass", "[skeleton][meta][clef]") {
    detail::Gray gray = aiaomr::skeleton::test_support::blank_page(kPageWidth, kPageHeight, 255);
    const std::vector<float> lines = treble_lines();
    draw_staff(gray, lines);
    const DrawnClef drawn = draw_treble(gray, lines, 68);
    // 真实 treble 行紧跟谱号的调号/拍号黑块会被旧 F 路径圆点扫描误计成 ≥2 个“圆点”
    // （Hello page-01 实测 dots=3）；高谱号带必须在 F 判 bass 后仍独立复核并纠正为 treble。
    const int center_x = drawn.x0 + drawn.width + 8;
    const int centers_y[2] = {static_cast<int>(std::lround((lines[1] + lines[2]) / 2.0)),
                              static_cast<int>(std::lround((lines[2] + lines[3]) / 2.0))};
    for (const int center_y : centers_y) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                if (dx * dx + dy * dy <= 16) {
                    aiaomr::skeleton::test_support::plot(gray, center_x + dx, center_y + dy, kInk);
                }
            }
        }
    }
    detail::SystemCore core = make_core({lines}, 16.0f);
    const detail::SystemHeader header =
        detail::detect_system_header(gray, core, kCut, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    CHECK(row.clef == skeleton::Clef::kTreble);
    CHECK(row.clef_explicit);
    CHECK(row.clef_box.x >= drawn.x0 - 1);
    CHECK(row.clef_box.x1() <= drawn.x0 + drawn.width + 2);
    CHECK_FALSE(has_warning(header, "clef_dots_missing"));
}
