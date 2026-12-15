// P2-8：detect_band_header 拆为分阶段 helper 后的契约回归。用小型合成字形锁定：
// 谱号+冒号点 → 调号链/拍号 → header 切线的字段、告警顺序与兜底路径；不依赖评估语料。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "../support.hpp"
#include "../../internal/header.hpp"
#include "../../meta/meta_internal.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace common = aiaomr::common;

namespace {

constexpr int kWidth = 300;
constexpr int kHeight = 120;

void plot_block(detail::Gray& gray, int x0, int x1, int y0, int y1) {
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            skeleton::test_support::plot(gray, x, y, 0);
        }
    }
}

// 五线 staff（线距 10px = 1deg）铺满页宽，x_left=0；header 字形画在谱带内。
detail::Gray make_page() {
    detail::Gray gray = skeleton::test_support::blank_page(kWidth, kHeight, 255);
    for (const int y : {40, 50, 60, 70, 80}) {
        for (int x = 0; x < kWidth; ++x) {
            skeleton::test_support::plot(gray, x, y, 0);
        }
    }
    return gray;
}

detail::SystemCore make_system() {
    detail::SystemCore system;
    system.page = 0;
    system.top = 30;
    system.bottom = 90;
    system.deg = 10.0f;
    system.staff_lines = {40.0f, 50.0f, 60.0f, 70.0f, 80.0f};
    skeleton::SystemRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.lines = system.staff_lines;
    system.rows.push_back(row);
    return system;
}

// 宽 20px（2deg）、高约 44px（4.4deg）的 F 谱号实体块（跨谱线，谱线擦除后仍够高）。
void plot_clef(detail::Gray& gray) {
    plot_block(gray, 20, 39, 30, 76);
}

// F 谱号右侧两个小圆点：3x3px，落在 dots 搜索窗与谱带内、避开被擦除的谱线行。
void plot_clef_dots(detail::Gray& gray) {
    plot_block(gray, 45, 47, 54, 56);
    plot_block(gray, 51, 53, 64, 66);
}

bool has_warning(const detail::SystemHeader& header, const std::string& code) {
    for (const skeleton::SkeletonWarning& warning : header.warnings) {
        if (warning.code == code) {
            return true;
        }
    }
    return false;
}

detail::HeaderItem make_item(int x0, int x1, int top, int bottom) {
    detail::HeaderItem item;
    item.run = detail::ColumnRun{x0, x1, top, bottom};
    item.abs_x0 = x0;
    item.abs_x1 = x1;
    return item;
}

} // namespace

TEST_CASE("skeleton band header: 谱号+冒号点识别为 F 谱号并给出 header 切线",
          "[skeleton][meta][header]") {
    detail::Gray gray = make_page();
    plot_clef(gray);
    plot_clef_dots(gray);
    const detail::SystemHeader header =
        detail::detect_system_header(gray, make_system(), 128.0, skeleton::SkeletonThresholds{});
    REQUIRE(header.rows.size() == 1);
    CHECK(header.warnings.empty());
    const detail::RowHeader& row = header.rows.front();
    CHECK(row.kind == skeleton::RowKind::kStaff);
    CHECK(row.row_index == 0);
    CHECK(row.clef == skeleton::Clef::kBass);
    CHECK(row.clef_explicit);
    // 切线：谱号框含冒号点右缘（53），fallback 字形串右缘 58；单行不启用 extend。
    CHECK(row.clef_key_right == 53);
    CHECK(row.time_right == 0);
    CHECK(row.header_right == 57);
    CHECK(row.header_string_right == 58);
    CHECK_FALSE(row.key_explicit);
    CHECK_FALSE(row.time_explicit);
    CHECK(row.key_fifths == 0);
    CHECK(row.beats == 0);
    CHECK(row.beat_type == 0);
    CHECK(row.key_box.empty());
    CHECK(row.time_box.empty());
    CHECK(row.clef_box.x == 20);
    CHECK(row.clef_box.y == 33);
    CHECK(row.clef_box.width == 33);
    CHECK(row.clef_box.height == 44);
    CHECK(header.max_header_right() == 57);
    CHECK(header.first_staff_row().header_right == 57);
}

TEST_CASE("skeleton band header: 谱号缺冒号点时保留 Unknown 并告警，切线仍按谱号框",
          "[skeleton][meta][header]") {
    detail::Gray gray = make_page();
    plot_clef(gray);
    const detail::SystemHeader header =
        detail::detect_system_header(gray, make_system(), 128.0, skeleton::SkeletonThresholds{});
    REQUIRE(header.warnings.size() == 1);
    CHECK(header.warnings.front().code == "clef_dots_missing");
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    CHECK(row.clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(row.clef_explicit);
    CHECK(row.clef_box.x == 20);
    CHECK(row.clef_box.y == 33);
    CHECK(row.clef_box.width == 20);
    CHECK(row.clef_box.height == 44);
    CHECK(row.clef_key_right == 40);
    CHECK(row.header_right == 44);
    CHECK(row.header_string_right == 44);
    CHECK(row.time_right == 0);
}

TEST_CASE("skeleton band header: 无谱号时按字形串兜底并保留告警顺序", "[skeleton][meta][header]") {
    detail::Gray gray = make_page();
    plot_block(gray, 10, 14, 55, 58); // 宽 5px，不构成谱号；只作兜底字形串
    const detail::SystemHeader header =
        detail::detect_system_header(gray, make_system(), 128.0, skeleton::SkeletonThresholds{});
    REQUIRE(header.warnings.size() == 2);
    CHECK(header.warnings[0].code == "clef_not_found");
    CHECK(header.warnings[1].code == "header_right_fallback");
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    CHECK(row.clef == skeleton::Clef::kUnknown);
    CHECK_FALSE(row.clef_explicit);
    CHECK(row.clef_box.empty());
    CHECK_FALSE(row.key_explicit);
    CHECK_FALSE(row.time_explicit);
    CHECK(row.clef_key_right == 0);
    CHECK(row.header_right == 19);
    CHECK(row.header_string_right == 19);
}

TEST_CASE("skeleton band header: 拍号形状字形进入链并报 time_uncertain，切线取拍号右缘",
          "[skeleton][meta][header]") {
    detail::Gray gray = make_page();
    plot_clef(gray);
    plot_clef_dots(gray);
    // 宽 10px（1deg）、高 40px（4deg）、上下 split 且与调号链间隙 ≤1.1deg。
    plot_block(gray, 60, 69, 38, 55);
    plot_block(gray, 60, 69, 62, 77);
    const detail::SystemHeader header =
        detail::detect_system_header(gray, make_system(), 128.0, skeleton::SkeletonThresholds{});
    REQUIRE(header.warnings.size() == 1);
    CHECK(header.warnings.front().code == "time_uncertain");
    CHECK(header.warnings.front().message.find("digits unreadable") != std::string::npos);
    REQUIRE(header.rows.size() == 1);
    const detail::RowHeader& row = header.rows.front();
    CHECK(row.clef == skeleton::Clef::kBass);
    CHECK(row.clef_explicit);
    CHECK_FALSE(row.time_explicit);
    CHECK(row.beats == 0);
    CHECK(row.beat_type == 0);
    CHECK(row.time_box.x == 60);
    CHECK(row.time_box.y == 38);
    CHECK(row.time_box.width == 10);
    CHECK(row.time_box.height == 40);
    CHECK(row.time_right == 69);
    CHECK(row.clef_key_right == 53);
    // 拍号右缘 69 大于谱号右缘 53：header_right = 69 + end_pad 4 = 73。
    CHECK(row.header_right == 73);
    CHECK(row.header_string_right == 74);
    CHECK_FALSE(has_warning(header, "clef_not_found"));
}

TEST_CASE("skeleton band header: 调号按升降号个数给 fifths，不猜大小调",
          "[skeleton][meta][header]") {
    const skeleton::SkeletonThresholds thresholds;
    const auto flats = [](int count) {
        std::vector<detail::AccidentalKind> kinds(static_cast<std::size_t>(count),
                                                  detail::AccidentalKind::kFlat);
        return kinds;
    };
    const auto sharps = [](int count) {
        std::vector<detail::AccidentalKind> kinds(static_cast<std::size_t>(count),
                                                  detail::AccidentalKind::kSharp);
        return kinds;
    };
    SECTION("无升降号：不给调号") {
        detail::BandHeader header;
        detail::resolve_band_key({}, thresholds, header);
        CHECK(header.warnings.empty());
        CHECK_FALSE(header.key_explicit);
        CHECK(header.key_fifths == 0);
        CHECK(header.key_major);
    }
    SECTION("两个降号：fifths=-2，key_major 保持默认 true") {
        detail::BandHeader header;
        detail::resolve_band_key(flats(2), thresholds, header);
        CHECK(header.warnings.empty());
        CHECK(header.key_explicit);
        CHECK(header.key_fifths == -2);
        CHECK(header.key_major);
    }
    SECTION("三个升号：fifths=+3") {
        detail::BandHeader header;
        detail::resolve_band_key(sharps(3), thresholds, header);
        CHECK(header.warnings.empty());
        CHECK(header.key_explicit);
        CHECK(header.key_fifths == 3);
        CHECK(header.key_major);
    }
    SECTION("上限内 7 个升号仍可读") {
        detail::BandHeader header;
        detail::resolve_band_key(sharps(7), thresholds, header);
        CHECK(header.warnings.empty());
        CHECK(header.key_explicit);
        CHECK(header.key_fifths == 7);
    }
    SECTION("升降混合：告警且不写调号") {
        detail::BandHeader header;
        detail::resolve_band_key({detail::AccidentalKind::kFlat, detail::AccidentalKind::kSharp},
                                 thresholds, header);
        REQUIRE(header.warnings.size() == 1);
        CHECK(header.warnings.front().code == "key_uncertain");
        CHECK(header.warnings.front().message.find("mixed flat/sharp") != std::string::npos);
        CHECK_FALSE(header.key_explicit);
        CHECK(header.key_fifths == 0);
    }
    SECTION("超过上限：告警且不写调号") {
        detail::BandHeader header;
        detail::resolve_band_key(sharps(8), thresholds, header);
        REQUIRE(header.warnings.size() == 1);
        CHECK(header.warnings.front().code == "key_uncertain");
        CHECK(header.warnings.front().message.find("too many accidentals") != std::string::npos);
        CHECK_FALSE(header.key_explicit);
        CHECK(header.key_fifths == 0);
    }
}

TEST_CASE("skeleton band header: header 字形链在间隙/伸谱表/小节线形处终止",
          "[skeleton][meta][header]") {
    const skeleton::SkeletonThresholds thresholds;
    detail::InkBand band;
    band.origin_x = 0;
    band.origin_y = 90; // staff_top=100 / staff_bottom=140；局部 top=15 → 页 y=105
    const std::vector<detail::HeaderItem> in_band = {
        make_item(10, 29, 0, 30), make_item(35, 44, 15, 40), make_item(50, 59, 15, 40)};
    // 间隙 6px、4px 均 ≤ join_gap 11px，且都在谱表带内（±0.35deg=3.5px）。
    CHECK(detail::header_chain_end(in_band, band, 0, 100.0, 140.0, 10.0, thresholds) == 3);
    // 谱号未定位时不扫链。
    CHECK(detail::header_chain_end(in_band, band, -1, 100.0, 140.0, 10.0, thresholds) == 3);

    std::vector<detail::HeaderItem> gap = in_band;
    gap.push_back(make_item(71, 80, 15, 40)); // 相对 cursor=59 间隙 12px > 11px
    CHECK(detail::header_chain_end(gap, band, 0, 100.0, 140.0, 10.0, thresholds) == 3);

    std::vector<detail::HeaderItem> outside = in_band;
    outside[2] = make_item(50, 59, 55, 65); // 局部 top=55 → 页 y=145 > 143.5
    CHECK(detail::header_chain_end(outside, band, 0, 100.0, 140.0, 10.0, thresholds) == 2);

    std::vector<detail::HeaderItem> barline = in_band;
    barline[2] = make_item(50, 55, 7, 49); // 宽 6px（0.6deg）、高 43px（4.3deg）
    CHECK(detail::header_chain_end(barline, band, 0, 100.0, 140.0, 10.0, thresholds) == 2);
}

TEST_CASE("skeleton band header: 多行 extend fallback 生效且 header 切线夹在页宽内",
          "[skeleton][meta][header]") {
    const skeleton::SkeletonThresholds thresholds;
    detail::Gray gray;
    gray.width = 500;
    std::vector<detail::HeaderItem> items = {make_item(10, 30, 0, 10)};

    SECTION("fallback 超出角色右缘：多行系统取 fallback") {
        detail::BandHeader header;
        header.clef_box = common::Rect{20, 10, 30, 40}; // x1=50
        detail::resolve_band_header_right(gray, 10.0, thresholds, items, /*clef_index=*/0,
                                          /*key_right=*/70, /*timesig_right=*/90,
                                          /*extend_with_fallback=*/true, /*fallback_right=*/150,
                                          header);
        CHECK(header.clef_key_right == 70);
        CHECK(header.header_string_right == 150);
        CHECK(header.header_right == 150);
        CHECK(header.warnings.empty());
    }
    SECTION("角色右缘超过页宽：夹到 gray.width") {
        detail::BandHeader header;
        detail::resolve_band_header_right(gray, 10.0, thresholds, items, /*clef_index=*/0,
                                          /*key_right=*/-1, /*timesig_right=*/499,
                                          /*extend_with_fallback=*/false,
                                          /*fallback_right=*/-1, header);
        CHECK(header.clef_key_right == 30); // 无 clef_box 时退回字形右缘
        CHECK(header.header_string_right == 0);
        CHECK(header.header_right == 500);
        CHECK(header.warnings.empty());
    }
}
