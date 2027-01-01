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
#include "io.hpp"
#include "../../evidence/serialize.hpp"
#include "../../system/strip.hpp"
#include "../support.hpp"

// P2 新增公开路径（detect_systems / restack / dump systems）的入库测试：
// 用合成页（5 线 staff + 4 线 TAB）跑公开 API，断言默认开启（detect_systems=true）、显式关闭
// 口径、批量/流式等价、restack 切页与原页落盘、流式 + restack 的错误语义，以及 systems.json
// 的写盘条件。

namespace {

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
using aiaomr::purify::test_support::repo_root;
using aiaomr::test_support::fill_rect;
using aiaomr::test_support::make_image;
using aiaomr::test_support::ScratchDir;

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
    common::Image image = make_image(kPageWidth, kPageHeight, 3, kWhite);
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
    common::Image image = make_image(width, height, 3, kWhite);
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

// P 页尺度归一用例：把线距 8/40/25 分别推到 20/30 区间边界。
purify::PurifyOptions scale_options(int page_max_side) {
    purify::PurifyOptions options = base_options();
    options.page_max_side_px = page_max_side;
    options.min_staff_spacing_px = 20.0;
    options.max_staff_spacing_px = 30.0;
    return options;
}

std::filesystem::path trace_dir(const std::string& name) {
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
            a.rows[index].lines != b.rows[index].lines ||
            a.rows[index].instrument != b.rows[index].instrument ||
            a.rows[index].track != b.rows[index].track ||
            a.rows[index].disposition != b.rows[index].disposition ||
            a.rows[index].target != b.rows[index].target ||
            a.rows[index].transpose_semitones != b.rows[index].transpose_semitones) {
            return false;
        }
    }
    return true;
}

} // namespace

TEST_CASE("purify API: detect_systems 默认开启并产出 systems/rows", "[purify][api][system]") {
    const purify::PurifyOptions options = base_options();
    const auto result = purify::purify(make_score_page(), profile_with_rows(), options);
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();
    REQUIRE(set.pages.size() == 1);
    const purify::PurifiedPage& page = set.pages.front();
    CHECK_FALSE(page.restacked);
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
    // 旧 flat rows（row_plan 为空）兼容投影：元数据为默认值。
    CHECK(system.rows[0].instrument == recognition::Instrument::kUnknown);
    CHECK_FALSE(system.rows[0].track.has_value());
    CHECK(system.rows[0].disposition == common::RowDisposition::kKeep);
    CHECK_FALSE(system.rows[0].target);
    CHECK_FALSE(system.rows[0].transpose_semitones.has_value());
    CHECK(system.deg == Catch::Approx(static_cast<float>(kStaffSpacing)).margin(0.06));
    CHECK(has_warning(set, "system_band_clipped"));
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
        CHECK(batch_page.image.empty());
        CHECK(streamed_page.image.empty());
        CHECK(batch_page.image_width == streamed_page.image_width);
        CHECK(batch_page.image_height == streamed_page.image_height);
        CHECK(batch_page.layout == streamed_page.layout);
        REQUIRE(batch_page.systems.size() == streamed_page.systems.size());
        REQUIRE(batch_page.systems.size() == 1);
        CHECK(same_system(batch_page.systems.front(), streamed_page.systems.front()));
        CHECK(batch_page.systems.front().index == static_cast<int>(index) + 1);
    }
    CHECK(same_warnings(batch_set.report.warnings, streamed.report.warnings));
    CHECK(has_warning(batch_set, "system_band_clipped"));
    // 系统级交付：批量与流式都按页系统顺序展平；流式逐页 append 不重复/不漏。
    REQUIRE(batch_set.systems.size() == streamed.systems.size());
    REQUIRE(batch_set.systems.size() == 2);
    for (std::size_t index = 0; index < batch_set.systems.size(); ++index) {
        CHECK(same_system(batch_set.systems[index].system, streamed.systems[index].system));
        CHECK(batch_set.systems[index].frame.page_rect.x ==
              streamed.systems[index].frame.page_rect.x);
        CHECK(batch_set.systems[index].frame.page_rect.y ==
              streamed.systems[index].frame.page_rect.y);
        CHECK(batch_set.systems[index].frame.image.pixels ==
              streamed.systems[index].frame.image.pixels);
    }
}

TEST_CASE("purify API: PurifiedSystems mirror page crops and virtual page geometry",
          "[purify][api][system]") {
    const purify::PurifyOptions options = base_options();
    const auto result = purify::purify(make_score_page(), profile_with_rows(), options);
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();
    REQUIRE(set.pages.size() == 1);
    const purify::PurifiedPage& page = set.pages.front();
    REQUIRE(page.systems.size() == 1);
    REQUIRE(set.systems.size() == 1);
    const purify::PurifiedSystem& record = set.systems.front();
    CHECK(same_system(record.system, page.systems.front()));
    // 单系统页：系统条覆盖整页，投影与条像素/坐标一致。
    CHECK(page.image.empty());
    CHECK(record.frame.page_rect.x == 0);
    CHECK(record.frame.page_rect.y == 0);
    CHECK(record.frame.page_rect.width == page.image_width);
    CHECK(record.frame.page_rect.height == page.image_height);
    CHECK(record.frame.page_width == page.image_width);
    CHECK(record.frame.page_height == page.image_height);
    CHECK(record.frame.neighbor_top == 0);
    CHECK(record.frame.neighbor_bottom == page.image_height);
    CHECK(record.frame.image.width == page.image_width);
    CHECK(record.frame.image.height == page.image_height);
    const std::vector<int> page_indices{0};
    const auto projected = purify::compose_pages(set, page_indices, true);
    REQUIRE(projected.ok());
    CHECK(record.frame.image.pixels == projected.value().front().image.pixels);
    CHECK(record.frame.mask.empty());
    CHECK(record.source_frames == page.source_frames);

    // detect_systems=false 不产 systems，也不产生系统级交付。
    purify::PurifyOptions no_systems = options;
    no_systems.detect_systems = false;
    const auto skipped = purify::purify(make_score_page(), profile_with_rows(), no_systems);
    REQUIRE(skipped.ok());
    CHECK(skipped.value().pages.front().systems.empty());
    CHECK(skipped.value().systems.empty());
}

TEST_CASE("purify compose_pages: system strips reconstruct the exact virtual page",
          "[purify][api][compose]") {
    std::vector<common::Image> frames{make_score_page(), make_score_page()};
    purify::PurifyOptions options = base_options();
    options.keep_page_mask = true;
    const auto result = purify::purify(std::span<const common::Image>(frames.data(), frames.size()),
                                       profile_with_rows(), options);
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();
    REQUIRE(set.pages.size() == 2);
    const std::vector<int> indices{0, 1};
    const auto projected = purify::compose_pages(set, indices, true);
    REQUIRE(projected.ok());
    REQUIRE(projected.value().size() == 2);
    for (std::size_t index = 0; index < 2; ++index) {
        const purify::PurifiedPage& source = set.pages[index];
        const purify::PurifiedPage& page = projected.value()[index];
        CHECK(source.image.empty());
        CHECK(page.index == source.index);
        CHECK(page.image_width == source.image_width);
        CHECK(page.image_height == source.image_height);
        CHECK(page.image.width == source.image_width);
        CHECK(page.image.height == source.image_height);
        CHECK(page.image.channels == 3);
        // 单系统页：整页条即投影；mask 也随条重建。
        const purify::PurifiedSystem& strip = set.systems[index];
        CHECK(strip.frame.image.pixels == page.image.pixels);
        CHECK(page.mask.width == source.mask.width);
        CHECK(page.mask.height == source.mask.height);
        CHECK(page.mask.bits == source.mask.bits);
        CHECK(page.systems.size() == source.systems.size());
        CHECK(page.source_frames == source.source_frames);
        CHECK(page.source_id == source.source_id);
        CHECK(page.seams == source.seams);
    }
    // 投影接口不依赖 pages[].image：清空页图后仍能重建。
    purify::PurifiedSet stripped = set;
    for (purify::PurifiedPage& page : stripped.pages) {
        page.image = common::Image{};
        page.mask = purify::Mask{};
    }
    const auto stripped_projection = purify::compose_pages(stripped, indices, true);
    REQUIRE(stripped_projection.ok());
    for (std::size_t index = 0; index < 2; ++index) {
        CHECK(stripped_projection.value()[index].image.pixels ==
              projected.value()[index].image.pixels);
    }
    // 页码必须升序且无重复，越界显式失败。
    const std::vector<int> reversed{1, 0};
    CHECK_FALSE(purify::compose_pages(set, reversed, false).ok());
    const std::vector<int> out_of_range{2};
    CHECK_FALSE(purify::compose_pages(set, out_of_range, false).ok());
}

TEST_CASE("purify strip: adjacent system bands include context margin", "[purify][api][strip]") {
    purify::PurifiedPage page;
    page.image = make_image(40, 120, 3, kWhite);
    purify::ScoreSystem first;
    first.index = 1;
    first.page = 0;
    first.band = common::Rect{0, 10, 40, 30};
    first.core = common::Rect{0, 10, 40, 30};
    first.deg = 8.0f;
    purify::ScoreSystem second = first;
    second.index = 2;
    second.band = common::Rect{0, 40, 40, 30};
    second.core = common::Rect{0, 40, 40, 30};
    page.systems = {first, second};
    const std::vector<purify::PurifiedSystem> records = purify::detail::build_system_records(page);
    REQUIRE(records.size() == 2);
    // 相邻 band：第二系统条从 band.y-4 起（与 measure_split ROI 对齐），不是只从
    // prev.band.y1=band.y 起；第一系统条向下至少到 band.y1+max(4,3deg)。
    CHECK(records[1].frame.page_rect.y == 36);
    CHECK(records[0].frame.page_rect.y + records[0].frame.page_rect.height >= 64);
    CHECK(records[1].frame.neighbor_top == 40);
    CHECK(records[0].frame.neighbor_bottom == 40);
}

TEST_CASE("purify API: restack 端到端切页、编号连续且原页落盘", "[purify][api][system]") {
    std::vector<common::Image> frames{make_score_page(), make_score_page()};
    purify::PurifyOptions options = base_options();
    options.detect_systems = true;
    options.restack = true;
    // band 高 120 + 2×10 px 留白 = 140 ≤ 200，不触发溢出；gap = 10×8 = 80 px 让两条系统
    // 无法同页（10+120+80+120+10 = 340 > 200），强制在 band 之间换页。
    options.restack_gap_deg = 10.0;
    ScratchDir original_dir(trace_dir("original"));
    options.original_png_dir = original_dir.path().string();

    const auto result = purify::purify(std::span<const common::Image>(frames.data(), frames.size()),
                                       profile_with_rows(), options);
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();
    REQUIRE(set.pages.size() == 2);
    const std::vector<int> page_indices{0, 1};
    const auto projected = purify::compose_pages(set, page_indices, true);
    REQUIRE(projected.ok());

    int expected_index = 1;
    for (std::size_t page_pos = 0; page_pos < set.pages.size(); ++page_pos) {
        const purify::PurifiedPage& page = set.pages[page_pos];
        CHECK(page.restacked == true);
        CHECK(page.image.empty());
        CHECK(projected.value()[page_pos].image.channels == 3);
        CHECK(page.image_height <= kPageWidth); // restack 分组预算 page_max_side_px = 200
        REQUIRE(page.systems.size() == 1);
        const purify::ScoreSystem& system = page.systems.front();
        CHECK(system.index == expected_index++);
        CHECK(system.page == page.index);
        // 不得切断 band：来源页已裁白边，band 高 = 裁后内容页高；band/core/rows 都在页内。
        CHECK(system.band.height == kCroppedPageHeight);
        CHECK(system.band.x >= 0);
        CHECK(system.band.y >= 0);
        CHECK(system.band.x1() <= page.image_width);
        CHECK(system.band.y1() <= page.image_height);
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

TEST_CASE("purify API: P restack 流式 append+finish 与批量逐字段一致",
          "[purify][api][system][restack]") {
    std::vector<common::Image> frames{make_score_page(), make_score_page(), make_score_page()};
    purify::PurifyOptions options = base_options();
    options.detect_systems = true;
    options.restack = true;
    // gap = 10deg 让三条系统各自成页（与 restack 端到端用例同口径）。
    options.restack_gap_deg = 10.0;
    options.keep_page_mask = true;
    const recognition::ImageProfile profile = profile_with_rows();
    const auto batch = purify::purify(std::span<const common::Image>(frames.data(), frames.size()),
                                      profile, options);
    REQUIRE(batch.ok());
    purify::PurifiedSet streamed;
    for (const common::Image& frame : frames) {
        REQUIRE(purify::purify_append(streamed, frame, profile, options).ok());
    }
    // restack 流式：append 期完成原页检测/ownership/裁条（页仍为原始页），finish 再做条投影。
    REQUIRE(streamed.pages.size() == frames.size());
    CHECK_FALSE(streamed.pages.front().systems.empty());
    CHECK_FALSE(streamed.systems.empty());
    REQUIRE(purify::purify_finish(streamed, profile, options).ok());

    const purify::PurifiedSet& expected = batch.value();
    REQUIRE(streamed.pages.size() == expected.pages.size());
    REQUIRE(streamed.pages.size() == 3);
    // to_json 覆盖页面/来源/掩码/接缝/尺度事件/warnings；duration_ms 是流式累计差异，剔除。
    common::Json expected_report = purify::to_json(expected);
    common::Json streamed_report = purify::to_json(streamed);
    expected_report.erase("duration_ms");
    streamed_report.erase("duration_ms");
    CHECK(expected_report == streamed_report);
    // systems.json 口径覆盖 systems/rows/band/core/重排标志；另核对重排页来源与尺寸快照。
    CHECK(purify::detail::to_systems_json(expected) == purify::detail::to_systems_json(streamed));
    for (std::size_t index = 0; index < expected.pages.size(); ++index) {
        CHECK(streamed.pages[index].restacked == expected.pages[index].restacked);
        CHECK(streamed.pages[index].source_id == expected.pages[index].source_id);
        CHECK(streamed.pages[index].image_width == expected.pages[index].image_width);
        CHECK(streamed.pages[index].image_height == expected.pages[index].image_height);
    }
}

TEST_CASE("purify API: purify_finish 仅接受 P restack 流式", "[purify][api][restack][error]") {
    purify::PurifiedSet sink;
    const auto non_restack = purify::purify_finish(sink, profile_with_rows(), base_options());
    REQUIRE_FALSE(non_restack.ok());
    CHECK(non_restack.error().code == common::ErrorCode::kPurifyFailed);
    CHECK(non_restack.error().message.find("restack") != std::string::npos);
    purify::PurifyOptions restack = base_options();
    restack.restack = true;
    const auto wrong_class =
        purify::purify_finish(sink, profile_of(recognition::InputClass::kV), restack);
    REQUIRE_FALSE(wrong_class.ok());
    CHECK(wrong_class.error().code == common::ErrorCode::kPurifyFailed);
}

TEST_CASE("purify dump: systems.json 与 band/core/rows 标注按开关出现",
          "[purify][api][system][dump]") {
    ScratchDir dump_dir(trace_dir("dump"));

    // 显式关闭：验证关闭路径不写 systems.json（与契约前输出一致）。
    purify::PurifyOptions options = base_options();
    options.detect_systems = false;
    const auto off =
        purify::purify(make_score_page(), profile_of(recognition::InputClass::kP), options);
    REQUIRE(off.ok());
    const auto dumped_off = purify::dump(off.value(), common::DumpOptions{dump_dir, false, true});
    REQUIRE(dumped_off.ok());
    CHECK_FALSE(std::filesystem::exists(dump_dir / "systems.json"));

    // 默认开启（不显式设置 detect_systems）时写 systems.json 与系统行标注。
    const purify::PurifyOptions default_options = base_options();
    const auto on = purify::purify(make_score_page(), profile_with_rows(), default_options);
    REQUIRE(on.ok());
    const auto dumped_on = purify::dump(on.value(), common::DumpOptions{dump_dir, false, true});
    REQUIRE(dumped_on.ok());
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
    const purify::PurifyOptions up = scale_options(4096);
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
    const purify::PurifyOptions down = scale_options(8192);
    const auto downscaled = purify::purify(make_staff_page(40, 400, 300),
                                           profile_of(recognition::InputClass::kP), down);
    REQUIRE(downscaled.ok());
    const purify::PurifiedSet& down_set = downscaled.value();
    REQUIRE(down_set.report.input_scale_events.size() == 1);
    CHECK(down_set.report.input_scale_events.front().estimated_deg == 40);
    CHECK(down_set.report.input_scale_events.front().target_deg == 30);
    CHECK(down_set.report.input_scale_events.front().scale == Catch::Approx(0.75));
    CHECK(down_set.report.input_scale_events.front().code == "input_downscaled");
    CHECK(down_set.pages.front().image_width == 300);
    CHECK(down_set.pages.front().image.empty());

    // 线距 25px 已在 20–30 区间内 → 不缩放。
    const purify::PurifyOptions ok = scale_options(8192);
    const auto kept =
        purify::purify(make_staff_page(25, 400, 300), profile_of(recognition::InputClass::kP), ok);
    REQUIRE(kept.ok());
    REQUIRE(kept.value().report.input_scale_events.size() == 1);
    CHECK(kept.value().report.input_scale_events.front().target_deg == 25);
    CHECK(kept.value().report.input_scale_events.front().scale == 1.0);
    CHECK(kept.value().report.input_scale_events.front().code == "input_scale_ok");
    CHECK(kept.value().pages.front().image_width == 400);
    CHECK_FALSE(has_warning(kept.value(), "p_scale_normalized"));

    // 测不到 staff 5 线组 → 明确失败，不静默输出未归一化巨页。
    const auto failed =
        purify::purify(make_staff_page(0, 400, 300), profile_of(recognition::InputClass::kP), up);
    REQUIRE_FALSE(failed.ok());
    CHECK(failed.error().code == common::ErrorCode::kPurifyFailed);
    CHECK(failed.error().message.find("p_staff_spacing_unmeasurable") != std::string::npos);
}

TEST_CASE("purify API: page_max_side 不再缩放识别页（T4）", "[purify][api][page_budget]") {
    purify::PurifyOptions options = base_options();
    options.page_max_side_px = 200;
    options.min_staff_spacing_px = 20.0;
    options.max_staff_spacing_px = 30.0;
    // 线距 25 已在区间内：P 归一化不缩放；旧实现会被 page_max_side=200 压到宽 200。
    const auto kept = purify::purify(make_staff_page(25, 400, 300),
                                     profile_of(recognition::InputClass::kP), options);
    REQUIRE(kept.ok());
    CHECK(kept.value().pages.front().image.empty());
    CHECK(kept.value().pages.front().image_width == 400);
    CHECK_FALSE(has_warning(kept.value(), "page_scaled"));
    const std::vector<int> indices{0};
    const auto projected = purify::compose_pages(kept.value(), indices, true);
    REQUIRE(projected.ok());
    CHECK(projected.value().front().image.width == 400);

    // 线距 8 → 20deg 放大 2.5×：page_max_side 不再压低放大后的系统尺寸。
    const auto up = purify::purify(make_staff_page(8, 400, 300),
                                   profile_of(recognition::InputClass::kP), options);
    REQUIRE(up.ok());
    CHECK(up.value().pages.front().image_width == 1000);
    CHECK_FALSE(has_warning(up.value(), "page_scaled"));
}

TEST_CASE("purify API: 零系统页仅在需要页证据时保留 fallback（T4）",
          "[purify][api][compose][zero_system]") {
    recognition::ImageProfile profile = profile_of(recognition::InputClass::kP);
    common::SystemRowPattern pattern;
    pattern.binding = common::SystemBinding{2, 1};
    common::RowSpec staff;
    staff.kind = recognition::RowKind::kStaff;
    common::RowSpec tab;
    tab.kind = recognition::RowKind::kTab;
    pattern.rows = {staff, tab};
    profile.row_plan.patterns.push_back(pattern);

    purify::PurifyOptions with_images = base_options();
    with_images.keep_page_images = true;
    with_images.keep_page_mask = true;
    const auto kept = purify::purify(make_score_page(), profile, with_images);
    REQUIRE(kept.ok());
    REQUIRE(kept.value().pages.size() == 1);
    const purify::PurifiedPage& page = kept.value().pages.front();
    CHECK(page.systems.empty());
    CHECK(kept.value().systems.empty());
    REQUIRE_FALSE(page.image.empty());
    CHECK(page.image.width == page.image_width);
    CHECK(page.image.height == page.image_height);
    const std::vector<int> indices{0};
    const auto projected = purify::compose_pages(kept.value(), indices, true);
    REQUIRE(projected.ok());
    CHECK(projected.value().front().image.pixels == page.image.pixels);

    // 默认 no-review：零系统页也不保留页图，投影显式失败（不补白页）。
    const auto dropped = purify::purify(make_score_page(), profile, base_options());
    REQUIRE(dropped.ok());
    CHECK(dropped.value().pages.front().systems.empty());
    CHECK(dropped.value().pages.front().image.empty());
    CHECK_FALSE(purify::compose_pages(dropped.value(), indices, true).ok());
}

TEST_CASE("purify API: compose_pages 零系统页 fallback 保留 mask 语义（T4）",
          "[purify][api][compose][zero_system]") {
    purify::PurifiedSet set;
    purify::PurifiedPage page;
    page.index = 0;
    page.image = make_image(24, 16, 3, kWhite);
    fill_rect(page.image, common::Rect{2, 2, 6, 4}, kInk);
    page.image_width = page.image.width;
    page.image_height = page.image.height;
    page.mask.width = page.image.width;
    page.mask.height = page.image.height;
    page.mask.bits.assign(static_cast<std::size_t>(page.mask.width) * page.mask.height, 0);
    page.mask.bits[page.mask.index(3, 3)] = 255;
    const common::Image image = page.image;
    const purify::Mask mask = page.mask;
    set.pages.push_back(std::move(page));
    const std::vector<int> indices{0};
    const auto with_mask = purify::compose_pages(set, indices, true);
    REQUIRE(with_mask.ok());
    CHECK(with_mask.value().front().image.pixels == image.pixels);
    CHECK(with_mask.value().front().mask.bits == mask.bits);
    const auto without_mask = purify::compose_pages(set, indices, false);
    REQUIRE(without_mask.ok());
    CHECK(without_mask.value().front().mask.empty());
}

TEST_CASE("purify API: RowPlan 绑定缺失页显式 warning", "[purify][api][system][row_plan]") {
    recognition::ImageProfile profile = profile_of(recognition::InputClass::kP);
    common::SystemRowPattern pattern;
    pattern.binding = common::SystemBinding{2, 1};
    common::RowSpec staff;
    staff.kind = recognition::RowKind::kStaff;
    staff.instrument = recognition::Instrument::kBass;
    common::RowSpec tab;
    tab.kind = recognition::RowKind::kTab;
    pattern.rows = {staff, tab};
    profile.row_plan.patterns.push_back(pattern);
    const auto result = purify::purify(make_score_page(), profile, base_options());
    REQUIRE(result.ok());
    CHECK(has_warning(result.value(), "row_plan_binding_missing"));
    CHECK(result.value().pages.front().systems.empty());
}

TEST_CASE("purify API: P 批量跳过非法帧并遵守 max_pages", "[purify][api][batch]") {
    const recognition::ImageProfile profile = profile_of(recognition::InputClass::kP);
    SECTION("合法-非法-合法：坏帧跳过并记 frame_invalid，其余页照常产出") {
        std::vector<common::Image> frames{make_score_page(), common::Image{}, make_score_page()};
        const auto result = purify::purify(
            std::span<const common::Image>(frames.data(), frames.size()), profile, base_options());
        REQUIRE(result.ok());
        CHECK(result.value().pages.size() == 2);
        CHECK(result.value().report.dropped_frames == 1);
        CHECK(has_warning(result.value(), "frame_invalid"));
    }
    SECTION("全部非法：返回错误而不是空集") {
        std::vector<common::Image> frames{common::Image{}, common::Image{}};
        const auto result = purify::purify(
            std::span<const common::Image>(frames.data(), frames.size()), profile, base_options());
        REQUIRE_FALSE(result.ok());
        CHECK(result.error().code == common::ErrorCode::kPurifyFailed);
    }
    SECTION("max_pages=1：只产 1 页并记 max_pages_exceeded") {
        std::vector<common::Image> frames{make_score_page(), make_score_page()};
        purify::PurifyOptions options = base_options();
        options.max_pages = 1;
        const auto result = purify::purify(
            std::span<const common::Image>(frames.data(), frames.size()), profile, options);
        REQUIRE(result.ok());
        CHECK(result.value().pages.size() == 1);
        CHECK(has_warning(result.value(), "max_pages_exceeded"));
    }
}
