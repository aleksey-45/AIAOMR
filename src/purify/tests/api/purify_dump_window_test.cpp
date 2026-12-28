// Round 2 页窗口公共 API 回归：purify::dump_window 逐窗写出（页图/接缝图/annotations 追加）
// 与整批 dump 逐字节一致，收尾 metadata dump 覆盖重建 annotations/systems.json；覆盖 P 真实
// 净化结果与带掩码/接缝/拼接诊断的 V 页面、metadata-only 与缺页图报错、append 覆盖语义。
#include "catch_amalgamated.hpp"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "image.hpp"
#include "io.hpp"
#include "../../evidence/serialize.hpp"
#include "../support.hpp"

namespace {

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
using aiaomr::test_support::fill_rect;
using aiaomr::test_support::make_image;
using aiaomr::test_support::read_text;
using aiaomr::test_support::ScratchDir;

// 合成 P 页几何（与 purify_systems_api_test 同口径）：200×120，staff 5 线 + TAB 4 线。
constexpr int kPageWidth = 200;
constexpr int kPageHeight = 120;
constexpr int kStaffSpacing = 8;
constexpr int kStaffFirstLine = 10;
constexpr int kStaffLines = 5;
constexpr int kTabLines = 4;
constexpr int kTabSpacing = kStaffSpacing * 3 / 2;
constexpr int kStaffToTabGap = kStaffSpacing * 4;
constexpr int kLineThickness = 2;
constexpr int kInk = 30;

common::Image make_score_page() {
    common::Image image = make_image(kPageWidth, kPageHeight, 3, 255);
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

recognition::ImageProfile profile_with_rows() {
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    profile.provider = "test";
    profile.rows = {recognition::RowKind::kStaff, recognition::RowKind::kTab};
    return profile;
}

purify::PurifyOptions base_options() {
    purify::PurifyOptions options;
    options.page_max_side_px = kPageWidth;
    options.enable_denoise = false;
    options.enable_deskew = false;
    options.min_staff_spacing_px = 0.0;
    options.max_staff_spacing_px = 0.0;
    return options;
}

std::filesystem::path trace_dir(const std::string& name) {
    return aiaomr::purify::test_support::repo_root() / "build" / "tmp" / "purify_dump_window" /
           name;
}

std::span<const purify::PurifiedPage> page_window(const purify::PurifiedSet& set,
                                                  std::size_t offset, std::size_t count) {
    return std::span<const purify::PurifiedPage>(set.pages.data() + offset, count);
}

bool same_bytes(const std::filesystem::path& left, const std::filesystem::path& right) {
    REQUIRE(std::filesystem::is_regular_file(left));
    REQUIRE(std::filesystem::is_regular_file(right));
    return read_text(left) == read_text(right);
}

// V 风格合成页：非零 UI 掩码区 + 第一页接缝 + 一条系统；足够触发 mask/system/seam/帧标签 item。
purify::PurifiedPage make_video_like_page(int index) {
    purify::PurifiedPage page;
    page.image = make_image(64, 48, 3, 255);
    fill_rect(page.image, common::Rect{4, 4, 16, 10}, kInk);
    page.image_width = page.image.width;
    page.image_height = page.image.height;
    page.mask.width = page.image.width;
    page.mask.height = page.image.height;
    page.mask.bits.assign(static_cast<std::size_t>(page.mask.width) * page.mask.height, 0);
    for (int y = 4; y < 14; ++y) {
        for (int x = 36; x < 52; ++x) {
            page.mask.bits[page.mask.index(x, y)] = 255;
        }
    }
    page.index = index;
    page.source_id = index == 0 ? "shot_a..shot_b" : "shot_c";
    page.source_frames = {index, index + 1};
    if (index == 0) {
        page.seams = {24};
    }
    purify::ScoreSystem system;
    system.index = index + 1;
    system.page = index;
    system.source_page = index;
    system.band = common::Rect{0, 4, 64, 20};
    system.core = common::Rect{2, 8, 60, 8};
    system.deg = static_cast<float>(kStaffSpacing);
    purify::RowLine row;
    row.kind = recognition::RowKind::kStaff;
    row.lines = {8.0f, 10.0f, 12.0f, 14.0f, 16.0f};
    system.rows.push_back(row);
    page.systems.push_back(system);
    return page;
}

} // namespace

TEST_CASE("purify dump_window: P 两页逐窗写出与整批 dump 逐字节一致", "[purify][dump][window]") {
    std::vector<common::Image> frames{make_score_page(), make_score_page()};
    const auto result = purify::purify(std::span<const common::Image>(frames.data(), frames.size()),
                                       profile_with_rows(), base_options());
    REQUIRE(result.ok());
    const purify::PurifiedSet& set = result.value();
    REQUIRE(set.pages.size() == 2);
    REQUIRE(set.pages.front().image.empty());
    // T4：dump images=true 需要先按需投影（CLI 同路径）。
    const std::vector<int> page_indices{0, 1};
    auto projected = purify::compose_pages(set, page_indices, true);
    REQUIRE(projected.ok());
    purify::PurifiedSet projected_set = set;
    projected_set.pages = projected.take();
    ScratchDir root(trace_dir("p_window"));
    // 同 basename：annotations.json 的 stage_dir 取目录名，整批与逐窗才能逐字节对比。
    const std::filesystem::path batch_dir = root.path() / "batch" / "purify";
    const std::filesystem::path window_dir = root.path() / "window" / "purify";
    REQUIRE(purify::dump(projected_set, common::DumpOptions{batch_dir, true, true}).ok());
    // 第一窗 append=false 覆盖，第二窗 append=true 合并。
    REQUIRE(purify::dump_window(page_window(projected_set, 0, 1), projected_set.report,
                                common::DumpOptions{window_dir, true, true}, false)
                .ok());
    REQUIRE(purify::dump_window(page_window(projected_set, 1, 1), projected_set.report,
                                common::DumpOptions{window_dir, true, true}, true)
                .ok());
    // 窗口阶段不写整批汇总文件；页图与合并 annotations 与整批一致。
    CHECK_FALSE(std::filesystem::exists(window_dir / "systems.json"));
    for (const std::string name :
         {"page_001.purified.png", "page_002.purified.png", "annotations.json"}) {
        CHECK(same_bytes(batch_dir / name, window_dir / name));
    }
    // 收尾 metadata dump 覆盖重建 annotations（内容不变）并写 systems.json。
    const std::string merged = read_text(window_dir / "annotations.json");
    REQUIRE(purify::dump(projected_set, common::DumpOptions{window_dir, false, true}).ok());
    CHECK(read_text(window_dir / "annotations.json") == merged);
    CHECK(same_bytes(batch_dir / "annotations.json", window_dir / "annotations.json"));
    CHECK(same_bytes(batch_dir / "systems.json", window_dir / "systems.json"));
}

TEST_CASE("purify dump_window: V 掩码/接缝/拼接页逐窗写出与整批 dump 一致",
          "[purify][dump][window][v]") {
    purify::PurifiedSet set;
    set.report.cls = purify::PurifyClass::kV;
    set.report.input_frames = 5;
    set.report.dropped_frames = 1;
    set.report.output_pages = 2;
    set.report.stitch_assembly_json = "{\"schema_version\":1}";
    set.pages.push_back(make_video_like_page(0));
    set.pages.push_back(make_video_like_page(1));
    ScratchDir root(trace_dir("v_window"));
    const std::filesystem::path batch_dir = root.path() / "batch" / "purify";
    const std::filesystem::path window_dir = root.path() / "window" / "purify";
    REQUIRE(purify::dump(set, common::DumpOptions{batch_dir, true, true}).ok());
    REQUIRE(purify::dump_window(page_window(set, 0, 1), set.report,
                                common::DumpOptions{window_dir, true, true}, false)
                .ok());
    REQUIRE(purify::dump_window(page_window(set, 1, 1), set.report,
                                common::DumpOptions{window_dir, true, true}, true)
                .ok());
    // 页图、接缝图（仅第一页）、合并 annotations 与整批一致；汇总文件留给收尾。
    CHECK_FALSE(std::filesystem::exists(window_dir / "systems.json"));
    CHECK_FALSE(std::filesystem::exists(window_dir / "stitch_assembly.json"));
    CHECK_FALSE(std::filesystem::exists(window_dir / "page_002.stitch.png"));
    for (const std::string name : {"page_001.purified.png", "page_002.purified.png",
                                   "page_001.stitch.png", "annotations.json"}) {
        CHECK(same_bytes(batch_dir / name, window_dir / name));
    }
    // 窗口 annotations 含掩码/系统/接缝/帧标签（footer 由 PNG 字节与整批一致守）。
    const auto parsed = common::parse_json_file(window_dir / "annotations.json");
    REQUIRE(parsed.ok());
    std::size_t masks = 0;
    std::size_t seams = 0;
    std::size_t systems = 0;
    std::size_t labels = 0;
    for (const common::Json& item : parsed.value()["items"]) {
        const std::string kind = item.value("kind", "");
        masks += kind == "mask" ? 1 : 0;
        seams += kind == "seam" ? 1 : 0;
        systems += kind == "system" ? 1 : 0;
        labels += kind == "row_label" ? 1 : 0;
    }
    CHECK(masks == 2);
    CHECK(seams == 1);
    CHECK(systems == 2);
    CHECK(labels == 2);
    CHECK(parsed.value()["items"].size() == 19);
    // 收尾 metadata dump 覆盖重建 annotations/systems/stitch_assembly，与整批一致。
    const std::string merged = read_text(window_dir / "annotations.json");
    REQUIRE(purify::dump(set, common::DumpOptions{window_dir, false, true}).ok());
    CHECK(read_text(window_dir / "annotations.json") == merged);
    CHECK(same_bytes(batch_dir / "annotations.json", window_dir / "annotations.json"));
    CHECK(same_bytes(batch_dir / "systems.json", window_dir / "systems.json"));
    CHECK(same_bytes(batch_dir / "stitch_assembly.json", window_dir / "stitch_assembly.json"));
    // append=false 覆盖：单写第二窗后 annotations 只含第二页 items。
    const std::filesystem::path overwrite_dir = root.path() / "overwrite" / "purify";
    REQUIRE(purify::dump_window(page_window(set, 1, 1), set.report,
                                common::DumpOptions{overwrite_dir, false, true}, false)
                .ok());
    const auto single = common::parse_json_file(overwrite_dir / "annotations.json");
    REQUIRE(single.ok());
    CHECK(single.value()["items"].size() == 9);
    for (const common::Json& item : single.value()["items"]) {
        CHECK(item.value("image", "") == "page_002.purified.png");
    }
}

TEST_CASE("purify dump_window: metadata-only 允许缺页图，PNG 输出缺页图报 E_IMAGE_INVALID",
          "[purify][dump][window][error]") {
    purify::PurifiedSet set;
    set.report.cls = purify::PurifyClass::kV;
    set.report.input_frames = 2;
    set.report.output_pages = 2;
    set.report.stitch_assembly_json = "{\"schema_version\":1}";
    set.pages.push_back(make_video_like_page(0));
    set.pages.push_back(make_video_like_page(1));
    ScratchDir root(trace_dir("metadata_only"));
    const std::filesystem::path batch_dir = root.path() / "batch" / "purify";
    const std::filesystem::path window_dir = root.path() / "window" / "purify";
    // 页图释放（窗口处理完后的状态），只留 image_width/height 快照与掩码。
    for (purify::PurifiedPage& page : set.pages) {
        page.image = common::Image{};
    }
    REQUIRE(purify::dump(set, common::DumpOptions{batch_dir, false, true}).ok());
    REQUIRE(purify::dump_window(page_window(set, 0, 1), set.report,
                                common::DumpOptions{window_dir, false, true}, false)
                .ok());
    REQUIRE(purify::dump_window(page_window(set, 1, 1), set.report,
                                common::DumpOptions{window_dir, false, true}, true)
                .ok());
    CHECK(same_bytes(batch_dir / "annotations.json", window_dir / "annotations.json"));
    CHECK_FALSE(std::filesystem::exists(window_dir / "page_001.purified.png"));
    CHECK_FALSE(std::filesystem::exists(window_dir / "systems.json"));
    // 收尾 metadata dump 覆盖重建 annotations（内容不变）并写 systems.json。
    const std::string merged = read_text(window_dir / "annotations.json");
    REQUIRE(purify::dump(set, common::DumpOptions{window_dir, false, true}).ok());
    CHECK(read_text(window_dir / "annotations.json") == merged);
    CHECK(same_bytes(batch_dir / "systems.json", window_dir / "systems.json"));
    // images=true 缺页图必须显式失败，不静默丢页。
    const auto failed = purify::dump_window(page_window(set, 0, 1), set.report,
                                            common::DumpOptions{window_dir, true, true}, false);
    REQUIRE_FALSE(failed.ok());
    CHECK(failed.error().code == common::ErrorCode::kImageInvalid);
    CHECK(failed.error().message.find("page 0") != std::string::npos);
}

TEST_CASE("purify API: purify_owned 与批量 purify(span) 输出一致（P restack / S）",
          "[purify][api][owned]") {
    const std::vector<std::filesystem::path> no_raw_paths;
    purify::PurifyOptions restack = base_options();
    restack.restack = true;
    restack.restack_gap_deg = 10.0;
    restack.keep_page_mask = true;
    recognition::ImageProfile scroll_profile = profile_with_rows();
    scroll_profile.cls = recognition::InputClass::kS;
    scroll_profile.rows.clear();
    struct Case {
        recognition::ImageProfile profile;
        purify::PurifyOptions options;
    };
    const std::vector<Case> cases{{profile_with_rows(), restack}, {scroll_profile, base_options()}};
    for (const Case& test_case : cases) {
        std::vector<common::Image> frames{make_score_page(), make_score_page()};
        const auto borrowed =
            purify::purify(std::span<const common::Image>(frames.data(), frames.size()),
                           test_case.profile, test_case.options);
        REQUIRE(borrowed.ok());
        const auto owned =
            purify::purify_owned(frames, no_raw_paths, test_case.profile, test_case.options);
        REQUIRE(owned.ok());
        common::Json borrowed_report = purify::to_json(borrowed.value());
        common::Json owned_report = purify::to_json(owned.value());
        borrowed_report.erase("duration_ms");
        owned_report.erase("duration_ms");
        CHECK(borrowed_report == owned_report);
        CHECK(purify::detail::to_systems_json(borrowed.value()) ==
              purify::detail::to_systems_json(owned.value()));
    }
}
