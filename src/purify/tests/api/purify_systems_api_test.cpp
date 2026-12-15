#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "assertions.hpp"
#include "image.hpp"
#include "../../evidence/serialize.hpp"

// P2 新增公开路径（detect_systems / restack / dump systems）的入库测试：
// 用合成页（5 线 staff + 4 线 TAB）跑公开 API，断言默认开启（detect_systems=true）、显式关闭
// 口径、批量/流式等价、restack 切页与原页落盘、流式 + restack 的错误语义，以及 systems.json
// 的写盘条件。

namespace {

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
using aiaomr::test_support::fill_rect;
using aiaomr::test_support::result_has_warning;

// 合成页几何：200×120，staff 5 线（线距 8）+ TAB 4 线（弦距 12 = 1.5×8），
// 检测得到 1 条 band（高 120，band 贴页顶/底 → clipped）；页最长边 = page_max_side_px。
constexpr int kPageWidth = 200;
constexpr int kPageHeight = 120;
constexpr int kStaffSpacing = 8;
constexpr int kStaffFirstLine = 10;
constexpr int kStaffLines = 5;
constexpr int kTabLines = 4;
constexpr int kTabSpacing = kStaffSpacing * 3 / 2;
constexpr int kStaffToTabGap = kStaffSpacing * 4;
constexpr int kLineThickness = 2;
constexpr uint8_t kWhite = 255;
// 墨迹用深灰而不是纯黑：Otsu 对纯黑白二值图会返回 0（按“无墨迹”处理），30 与扫描页更接近。
constexpr uint8_t kInk = 30;
// 收口按内容框裁白边：外扩 ceil(0.01×max(200,120))=2px；ink 行范围 10..112（含线厚）→
// 裁后页高 = (112+2) - (10-2) = 106（合成页线画满整宽，横向无白边可裁）。
constexpr int kCroppedPageHeight = 106;

common::Image make_score_page() {
    common::Image image;
    image.width = kPageWidth;
    image.height = kPageHeight;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), kWhite);
    const auto paint_line = [&image](int y) {
        fill_rect(image, common::Rect{0, y, kPageWidth, kLineThickness}, kInk);
    };
    for (int line = 0; line < kStaffLines; ++line) {
        paint_line(kStaffFirstLine + line * kStaffSpacing);
    }
    const int tab_first = kStaffFirstLine + (kStaffLines - 1) * kStaffSpacing + kStaffToTabGap;
    for (int line = 0; line < kTabLines; ++line) {
        paint_line(tab_first + line * kTabSpacing);
    }
    return image;
}

// 只有 5 线 staff 的页：line_spacing 可调，用于验证 P 页内实测线距后的归一化比例。
common::Image make_staff_page(int line_spacing, int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), kWhite);
    const int first = height / 6;
    for (int line = 0; line < kStaffLines; ++line) {
        fill_rect(image, common::Rect{0, first + line * line_spacing, width, kLineThickness}, kInk);
    }
    return image;
}

recognition::ImageProfile profile_of(recognition::InputClass cls) {
    recognition::ImageProfile profile;
    profile.cls = cls;
    profile.provider = "test";
    return profile;
}

recognition::ImageProfile profile_with_rows() {
    recognition::ImageProfile profile = profile_of(recognition::InputClass::kP);
    profile.rows = {recognition::RowKind::kStaff, recognition::RowKind::kTab};
    return profile;
}

// P 流程的缩放由 page_max_side_px 决定，这里取 200（= 页最长边）保证合成页原样进检测；
// 关掉去噪/去斜，让线位与合成值逐像素一致。
purify::PurifyOptions base_options() {
    purify::PurifyOptions options;
    options.page_max_side_px = kPageWidth;
    options.enable_denoise = false;
    options.enable_deskew = false;
    // min/max_staff_spacing_px 只作用于 V/S 输入归一化；这里关闭以固定 V/S 基线。
    // P 的尺度在 p_flow 内按页实测后归一到 20–30deg 区间，由独立的 scale 用例覆盖。
    options.min_staff_spacing_px = 0.0;
    options.max_staff_spacing_px = 0.0;
    return options;
}

std::filesystem::path repo_root() {
    // AIAOMR_TEST_FIXTURES_DIR = <repo>/src/purify/tests/fixtures；上溯 4 级是仓库根。
    const std::filesystem::path fixtures = std::filesystem::path(AIAOMR_TEST_FIXTURES_DIR);
    return fixtures.parent_path().parent_path().parent_path().parent_path();
}

std::filesystem::path scratch_dir(const std::string& name) {
    // 受限沙箱下不写系统临时目录：统一放仓库 build/tmp。
    return repo_root() / "build" / "tmp" / "purify_systems_api" / name;
}

bool has_warning(const purify::PurifiedSet& set, const std::string& code) {
    return aiaomr::test_support::has_warning_code(set.report.warnings, code);
}

bool same_warnings(const std::vector<purify::PurifyWarning>& a,
                   const std::vector<purify::PurifyWarning>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t index = 0; index < a.size(); ++index) {
        if (a[index].code != b[index].code || a[index].message != b[index].message) {
            return false;
        }
    }
    return true;
}

bool same_system(const purify::ScoreSystem& a, const purify::ScoreSystem& b) {
    if (a.index != b.index || a.page != b.page || a.deg != b.deg ||
        a.deg_estimated != b.deg_estimated || a.layout_inferred != b.layout_inferred ||
        a.clipped_top != b.clipped_top || a.clipped_bottom != b.clipped_bottom ||
        a.source_page != b.source_page || a.mark_rows != b.mark_rows ||
        a.missing_rows != b.missing_rows) {
        return false;
    }
    const auto same_rect = [](const common::Rect& first, const common::Rect& second) {
        return first.x == second.x && first.y == second.y && first.width == second.width &&
               first.height == second.height;
    };
    if (!same_rect(a.band, b.band) || !same_rect(a.core, b.core)) {
        return false;
    }
    if (a.rows.size() != b.rows.size()) {
        return false;
    }
    for (std::size_t index = 0; index < a.rows.size(); ++index) {
        if (a.rows[index].kind != b.rows[index].kind ||
            a.rows[index].lines != b.rows[index].lines) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("purify API: 显式 detect_systems=false 不产出 systems/restack（关闭路径保留）",
          "[purify][api][system]") {
    purify::PurifyOptions options = base_options();
    options.detect_systems = false;
    const auto result =
        purify::purify(make_score_page(), profile_of(recognition::InputClass::kP), options);
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();
    REQUIRE(set.pages.size() == 1);
    const purify::PurifiedPage& page = set.pages.front();
    CHECK(page.systems.empty());
    CHECK(page.restacked == false);
    CHECK(page.layout.empty());
    CHECK_FALSE(purify::detail::has_systems(set));
    // 关闭开关时页面级字段：已按内容框裁掉白边（页面坐标即内容区，无 content 字段）、
    // 默认不产页面级 mask（只服务 dump/review 证据）、无 seams。
    CHECK(page.image.channels == 3);
    CHECK(page.image.width == kPageWidth);  // 合成页线画满整宽，横向无白边可裁
    CHECK(page.image.height < kPageHeight); // 纵向白边被裁掉
    CHECK(page.image.height > 0);
    CHECK(page.mask.empty());
    CHECK(page.seams.empty());
}

TEST_CASE("purify API: detect_systems 默认开启并产出 systems/rows", "[purify][api][system]") {
    REQUIRE(purify::PurifyOptions{}.detect_systems);
    const purify::PurifyOptions options = base_options();
    REQUIRE(options.detect_systems);
    const auto result = purify::purify(make_score_page(), profile_with_rows(), options);
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();
    REQUIRE(set.pages.size() == 1);
    const purify::PurifiedPage& page = set.pages.front();
    CHECK_FALSE(page.restacked);
    CHECK(purify::detail::has_systems(set));
    REQUIRE(page.layout.size() == 2);
    CHECK(page.layout[0] == recognition::RowKind::kStaff);
    CHECK(page.layout[1] == recognition::RowKind::kTab);
    REQUIRE(page.systems.size() == 1);
    const purify::ScoreSystem& system = page.systems.front();
    CHECK(system.index == 1);
    CHECK(system.page == 0);
    CHECK_FALSE(system.layout_inferred);
    CHECK(system.missing_rows.empty());
    REQUIRE(system.rows.size() == 2);
    CHECK(system.rows[0].kind == recognition::RowKind::kStaff);
    CHECK(system.rows[0].lines.size() == static_cast<std::size_t>(kStaffLines));
    CHECK(system.rows[1].kind == recognition::RowKind::kTab);
    CHECK(system.rows[1].lines.size() == static_cast<std::size_t>(kTabLines));
    CHECK(system.deg == Catch::Approx(static_cast<float>(kStaffSpacing)).margin(0.06));
    CHECK(has_warning(set, "system_band_clipped"));
}

TEST_CASE("purify API: P 类即使 keep_page_mask 也不产页面级 mask", "[purify][api][system]") {
    purify::PurifyOptions options = base_options();
    options.keep_page_mask = true;
    const auto result =
        purify::purify(make_score_page(), profile_of(recognition::InputClass::kP), options);
    REQUIRE(result.ok());
    const purify::PurifiedPage& page = result.value().pages.front();
    // P 不做 UI 检测，页面级 mask 恒全 0：没有信息可留，任何模式下都不分配。
    CHECK(page.mask.empty());
}

TEST_CASE("purify API: 批量与流式的 systems 逐字段一致", "[purify][api][system]") {
    std::vector<common::Image> frames{make_score_page(), make_score_page()};
    purify::PurifyOptions options = base_options();
    options.detect_systems = true;
    const recognition::ImageProfile profile = profile_with_rows();

    const auto batch = purify::purify(std::span<const common::Image>(frames.data(), frames.size()),
                                      profile, options);
    REQUIRE(batch.ok());
    purify::PurifiedSet streamed;
    for (const common::Image& frame : frames) {
        const auto appended = purify::purify_append(streamed, frame, profile, options);
        REQUIRE(appended.ok());
    }

    const purify::PurifiedSet& batch_set = batch.value();
    REQUIRE(batch_set.pages.size() == streamed.pages.size());
    REQUIRE(batch_set.pages.size() == 2);
    for (std::size_t index = 0; index < batch_set.pages.size(); ++index) {
        const purify::PurifiedPage& batch_page = batch_set.pages[index];
        const purify::PurifiedPage& streamed_page = streamed.pages[index];
        CHECK(batch_page.index == streamed_page.index);
        CHECK(batch_page.image.width == streamed_page.image.width);
        CHECK(batch_page.image.height == streamed_page.image.height);
        CHECK(batch_page.layout == streamed_page.layout);
        REQUIRE(batch_page.systems.size() == streamed_page.systems.size());
        REQUIRE(batch_page.systems.size() == 1);
        CHECK(same_system(batch_page.systems.front(), streamed_page.systems.front()));
        CHECK(batch_page.systems.front().index == static_cast<int>(index) + 1);
    }
    CHECK(same_warnings(batch_set.report.warnings, streamed.report.warnings));
    CHECK(has_warning(batch_set, "system_band_clipped"));
}

TEST_CASE("purify API: restack 端到端切页、编号连续且原页落盘", "[purify][api][system]") {
    std::vector<common::Image> frames{make_score_page(), make_score_page()};
    purify::PurifyOptions options = base_options();
    options.detect_systems = true;
    options.restack = true;
    // band 高 120 + 2×10 px 留白 = 140 ≤ 200，不触发溢出；gap = 10×8 = 80 px 让两条系统
    // 无法同页（10+120+80+120+10 = 340 > 200），强制在 band 之间换页。
    options.restack_gap_deg = 10.0;
    const std::filesystem::path original_dir = scratch_dir("original");
    std::error_code ignored;
    std::filesystem::remove_all(original_dir, ignored);
    options.original_png_dir = original_dir.string();

    const auto result = purify::purify(std::span<const common::Image>(frames.data(), frames.size()),
                                       profile_with_rows(), options);
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();
    REQUIRE(set.pages.size() == 2);

    int expected_index = 1;
    for (const purify::PurifiedPage& page : set.pages) {
        CHECK(page.restacked == true);
        CHECK(page.image.channels == 3);
        CHECK(page.image.height <= kPageWidth); // page_max_side_px = 200
        REQUIRE(page.systems.size() == 1);
        const purify::ScoreSystem& system = page.systems.front();
        CHECK(system.index == expected_index++);
        CHECK(system.page == page.index);
        // 不得切断 band：来源页已裁白边，band 高 = 裁后内容页高；band/core/rows 都在页内。
        CHECK(system.band.height == kCroppedPageHeight);
        CHECK(system.band.x >= 0);
        CHECK(system.band.y >= 0);
        CHECK(system.band.x1() <= page.image.width);
        CHECK(system.band.y1() <= page.image.height);
        CHECK(system.core.x >= system.band.x);
        CHECK(system.core.y >= system.band.y);
        CHECK(system.core.x1() <= system.band.x1());
        CHECK(system.core.y1() <= system.band.y1());
        REQUIRE(system.rows.size() == 2);
        CHECK(system.rows[0].kind == recognition::RowKind::kStaff);
        CHECK(system.rows[0].lines.size() == static_cast<std::size_t>(kStaffLines));
        CHECK(system.rows[1].kind == recognition::RowKind::kTab);
        CHECK(system.rows[1].lines.size() == static_cast<std::size_t>(kTabLines));
        for (const purify::RowLine& row : system.rows) {
            for (const float line : row.lines) {
                CHECK(line >= static_cast<float>(system.band.y));
                CHECK(line <= static_cast<float>(system.band.y1()));
            }
        }
    }
    CHECK(expected_index == 3); // index 1..2 跨页连续

    // original_png_dir 非空时落盘重排前的原页：张数 = 源页数。
    std::size_t original_count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(original_dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".png") {
            ++original_count;
        }
    }
    CHECK(original_count == frames.size());
    CHECK(std::filesystem::is_regular_file(original_dir / "page_001.original.png"));
    CHECK(std::filesystem::is_regular_file(original_dir / "page_002.original.png"));
}

TEST_CASE("purify API: 流式 + restack 返回 kPurifyFailed", "[purify][api][system]") {
    purify::PurifyOptions options = base_options();
    options.detect_systems = true;
    options.restack = true;
    purify::PurifiedSet sink;
    const auto appended =
        purify::purify_append(sink, make_score_page(), profile_with_rows(), options);
    REQUIRE_FALSE(appended.ok());
    CHECK(appended.error().code == common::ErrorCode::kPurifyFailed);
    CHECK(appended.error().message.find("restack") != std::string::npos);
}

TEST_CASE("purify dump: systems.json 与 band/core/rows 标注按开关出现",
          "[purify][api][system][dump]") {
    const std::filesystem::path dump_dir = scratch_dir("dump");
    std::error_code ignored;
    std::filesystem::remove_all(dump_dir, ignored);

    // 显式关闭：验证关闭路径不写 systems.json（与契约前输出一致）。
    purify::PurifyOptions options = base_options();
    options.detect_systems = false;
    const auto off =
        purify::purify(make_score_page(), profile_of(recognition::InputClass::kP), options);
    REQUIRE(off.ok());
    purify::dump(off.value(), common::DumpOptions{dump_dir, false, true});
    // G2：detect_systems=false 时 systems 全空，不写 systems.json（输出与契约前一致）。
    CHECK_FALSE(purify::detail::has_systems(off.value()));
    CHECK_FALSE(std::filesystem::exists(dump_dir / "systems.json"));
    purify::PurifiedSet empty_set;
    CHECK_FALSE(purify::detail::has_systems(empty_set));

    // 默认开启（不显式设置 detect_systems）时写 systems.json 与系统行标注。
    const purify::PurifyOptions default_options = base_options();
    REQUIRE(default_options.detect_systems);
    const auto on = purify::purify(make_score_page(), profile_with_rows(), default_options);
    REQUIRE(on.ok());
    CHECK(purify::detail::has_systems(on.value()));
    purify::dump(on.value(), common::DumpOptions{dump_dir, false, true});
    REQUIRE(std::filesystem::is_regular_file(dump_dir / "systems.json"));
    const auto systems_json = common::parse_json_file(dump_dir / "systems.json");
    REQUIRE(systems_json.ok());
    REQUIRE(systems_json.value()["pages"].size() == 1);
    REQUIRE(systems_json.value()["pages"][0]["systems"].size() == 1);

    // G7：annotations.json 里带系统行标注（band/core/行线），供 review 图核对。
    const auto annotations = common::parse_json_file(dump_dir / "annotations.json");
    REQUIRE(annotations.ok());
    std::size_t system_items = 0;
    std::size_t core_items = 0;
    std::size_t row_line_items = 0;
    for (const common::Json& item : annotations.value()["items"]) {
        const std::string kind = item.value("kind", "");
        if (kind == "system") {
            ++system_items;
        } else if (kind == "crop") {
            ++core_items;
        } else if (kind == "staff_box") {
            ++row_line_items;
        }
    }
    CHECK(system_items == 1);
    CHECK(core_items == 1);
    CHECK(row_line_items == static_cast<std::size_t>(kStaffLines + kTabLines));
}

TEST_CASE("purify API: P 页尺度归一到 20–30deg 区间", "[purify][api][scale]") {
    // 线距 8px（< 20）→ 放大到 20deg；页上限放宽，避免物理 cap 掩盖归一化。
    purify::PurifyOptions up = base_options();
    up.page_max_side_px = 4096;
    up.min_staff_spacing_px = 20.0;
    up.max_staff_spacing_px = 30.0;
    const auto upscaled =
        purify::purify(make_score_page(), profile_of(recognition::InputClass::kP), up);
    REQUIRE(upscaled.ok());
    const purify::PurifiedSet& up_set = upscaled.value();
    REQUIRE(up_set.report.input_scale_events.size() == 1);
    const purify::PurifyScaleEvent& up_event = up_set.report.input_scale_events.front();
    CHECK(up_event.frame == 0);
    CHECK(up_event.estimated_deg == kStaffSpacing);
    CHECK(up_event.target_deg == 20);
    CHECK(up_event.scale == Catch::Approx(2.5));
    CHECK(up_event.code == "input_upscaled");
    CHECK(has_warning(up_set, "p_scale_normalized"));

    // 线距 40px（> 30）→ 缩小到 30deg。
    purify::PurifyOptions down = base_options();
    down.page_max_side_px = 8192;
    down.min_staff_spacing_px = 20.0;
    down.max_staff_spacing_px = 30.0;
    const auto downscaled = purify::purify(make_staff_page(40, 400, 300),
                                           profile_of(recognition::InputClass::kP), down);
    REQUIRE(downscaled.ok());
    const purify::PurifiedSet& down_set = downscaled.value();
    REQUIRE(down_set.report.input_scale_events.size() == 1);
    CHECK(down_set.report.input_scale_events.front().estimated_deg == 40);
    CHECK(down_set.report.input_scale_events.front().target_deg == 30);
    CHECK(down_set.report.input_scale_events.front().scale == Catch::Approx(0.75));
    CHECK(down_set.report.input_scale_events.front().code == "input_downscaled");
    CHECK(down_set.pages.front().image.width == 300);

    // 线距 25px 已在 20–30 区间内 → 不缩放。
    purify::PurifyOptions ok = base_options();
    ok.page_max_side_px = 8192;
    ok.min_staff_spacing_px = 20.0;
    ok.max_staff_spacing_px = 30.0;
    const auto kept =
        purify::purify(make_staff_page(25, 400, 300), profile_of(recognition::InputClass::kP), ok);
    REQUIRE(kept.ok());
    REQUIRE(kept.value().report.input_scale_events.size() == 1);
    CHECK(kept.value().report.input_scale_events.front().target_deg == 25);
    CHECK(kept.value().report.input_scale_events.front().scale == 1.0);
    CHECK(kept.value().report.input_scale_events.front().code == "input_scale_ok");
    CHECK(kept.value().pages.front().image.width == 400);
    CHECK_FALSE(has_warning(kept.value(), "p_scale_normalized"));

    // 测不到 staff 5 线组 → 明确失败，不静默输出未归一化巨页。
    const auto failed =
        purify::purify(make_staff_page(0, 400, 300), profile_of(recognition::InputClass::kP), up);
    REQUIRE_FALSE(failed.ok());
    CHECK(failed.error().code == common::ErrorCode::kPurifyFailed);
    CHECK(failed.error().message.find("p_staff_spacing_unmeasurable") != std::string::npos);
}

TEST_CASE("purify API: P 批量路径先按 input_max_side 预降采样再归一化", "[purify][api][scale]") {
    // 输入 800×600、线距 16px；input_max_side=400 先降到 400×300（线距 8），
    // 再按 20/8=2.5× 放大到 1000×750。若预降采样被丢弃，会按 16px 只放大 1.25×。
    purify::PurifyOptions options = base_options();
    options.page_max_side_px = 8192;
    options.input_max_side_px = 400;
    options.min_staff_spacing_px = 20.0;
    options.max_staff_spacing_px = 30.0;
    const auto result = purify::purify(make_staff_page(16, 800, 600),
                                       profile_of(recognition::InputClass::kP), options);
    REQUIRE(result.ok());
    REQUIRE(result.value().report.input_scale_events.size() == 1);
    const purify::PurifyScaleEvent& event = result.value().report.input_scale_events.front();
    CHECK(event.estimated_deg == 8);
    CHECK(event.target_deg == 20);
    CHECK(event.scale == Catch::Approx(2.5));
    CHECK(result.value().pages.front().image.width == 1000);
    // 收口按内容框裁白边：高度小于未裁前的 750，但谱线仍在页内。
    CHECK(result.value().pages.front().image.height < 750);
    CHECK(result.value().pages.front().image.height > 0);
}
