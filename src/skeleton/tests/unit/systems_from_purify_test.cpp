// skeleton 系统消费：只消费 purify systems[]（无 legacy 整页检测回退）；缺 systems 的页显式
// warning 并跳过；警告口径、行线精修、dump 字段。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "assertions.hpp"
#include "../support.hpp"

namespace skeleton = aiaomr::skeleton;
namespace purify = aiaomr::purify;
namespace common = aiaomr::common;
namespace recognition = aiaomr::recognition;

using aiaomr::test_support::result_has_warning;

namespace {

constexpr uint8_t kPaper = 255;
constexpr uint8_t kInk = 0;
constexpr int kPageWidth = 800;
constexpr int kPageHeight = 320;
constexpr float kDeg = 13.0f;
// 谱线/弦线在页面上的真实墨迹行（合成图与 purify rows 都用它构造）。
constexpr std::array<int, 5> kStaffRows{100, 113, 126, 139, 152};
constexpr std::array<int, 4> kTabRows{185, 207, 229, 251};

common::Image make_page_image() {
    common::Image image;
    image.width = kPageWidth;
    image.height = kPageHeight;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(kPageWidth) * kPageHeight, kPaper);
    return image;
}

void plot(common::Image& image, int x, int y, uint8_t value) {
    if (x < 0 || y < 0 || x >= image.width || y >= image.height) {
        return;
    }
    image.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(image.width) +
                 static_cast<std::size_t>(x)] = value;
}

// 一条完整系统：5 线 staff + 4 弦 TAB + 两条小节线，足够走通小节切分/header/号读取。
// 缺 systems 的页也用它作图，确保“未回退”的失败不是因为没有可检测的线组。
common::Image make_score_page() {
    common::Image image = make_page_image();
    for (const int y : kStaffRows) {
        for (int x = 80; x < 640; ++x) {
            plot(image, x, y, kInk);
        }
    }
    for (const int y : kTabRows) {
        for (int x = 80; x < 640; ++x) {
            plot(image, x, y, kInk);
        }
    }
    for (const int x : {100, 500}) {
        for (int y = kStaffRows.front() - 6; y <= kTabRows.back() + 6; ++y) {
            plot(image, x, y, kInk);
        }
    }
    return image;
}

purify::ScoreSystem make_score_system(int index, int page, bool offset_lines) {
    purify::ScoreSystem system;
    system.index = index;
    system.page = page;
    system.source_page = page;
    system.band = common::Rect{0, 70, kPageWidth, 190};
    system.core = common::Rect{0, 98, kPageWidth, 166};
    system.deg = kDeg;
    const int offset = offset_lines ? 1 : 0;
    purify::RowLine staff;
    staff.kind = common::RowKind::kStaff;
    for (const int y : kStaffRows) {
        staff.lines.push_back(static_cast<float>(y + offset));
    }
    purify::RowLine tab;
    tab.kind = common::RowKind::kTab;
    for (const int y : kTabRows) {
        tab.lines.push_back(static_cast<float>(y + offset));
    }
    system.rows.push_back(std::move(staff));
    system.rows.push_back(std::move(tab));
    return system;
}

purify::PurifiedPage make_page(int index, bool with_systems, bool offset_lines = false) {
    purify::PurifiedPage page;
    page.image = make_score_page();
    page.index = index;
    if (with_systems) {
        page.systems.push_back(make_score_system(1, index, offset_lines));
    }
    return page;
}

// T4：skeleton 只接受系统条。单系统合成页的条覆盖整页；页图从 pages[].image 移入 frame。
purify::PurifiedSet make_single_system_set(bool with_systems, bool offset_lines = false) {
    purify::PurifiedSet set;
    purify::PurifiedPage page = make_page(0, with_systems, offset_lines);
    page.image_width = page.image.width;
    page.image_height = page.image.height;
    if (with_systems) {
        purify::PurifiedSystem item;
        item.system = page.systems.front();
        item.frame.image = page.image;
        item.frame.page_rect = common::Rect{0, 0, page.image.width, page.image.height};
        item.frame.page_width = page.image.width;
        item.frame.page_height = page.image.height;
        item.frame.neighbor_top = 0;
        item.frame.neighbor_bottom = page.image.height;
        set.systems.push_back(std::move(item));
    }
    page.image = common::Image{};
    set.pages.push_back(std::move(page));
    return set;
}

// T2 follow-up：真实 V 页级 flatten/cut 由同页系统条重建，系统路径须与旧页路径逐字节一致。
purify::PurifiedSet purify_v_unit(const std::string& unit) {
    namespace fs = std::filesystem;
    const fs::path root = aiaomr::skeleton::test_support::repo_root();
    REQUIRE_FALSE(root.empty());
    const fs::path dir = root / "assessment" / "V" / "bass" / unit / "images";
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir)) {
        if (entry.is_regular_file() &&
            (entry.path().extension() == ".png" || entry.path().extension() == ".jpg")) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    std::vector<common::Image> frames;
    for (const fs::path& file : files) {
        auto image = common::decode_image(file);
        REQUIRE(image.ok());
        frames.push_back(image.take());
    }
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kV;
    purify::PurifyOptions options =
        purify::resolve_for_class(purify::PurifyOptions{}, recognition::InputClass::kV);
    auto purified = purify::purify(std::span<const common::Image>(frames), profile, options);
    REQUIRE(purified.ok());
    return purified.take();
}
} // namespace

TEST_CASE("skeleton: 消费 purify systems（band/rows/from_purify 与输入一致）", "[skeleton][p3]") {
    const purify::PurifiedSet set = make_single_system_set(/*with_systems=*/true);
    const purify::ScoreSystem input = set.pages.front().systems.front();

    skeleton::SkeletonOptions options; // 默认 polish=true；系统只来自 purify
    const auto result = skeleton::build_skeleton(set, options);
    REQUIRE(result.ok());
    REQUIRE(result.value().meta.systems.size() == 1);
    const skeleton::SystemLayout& layout = result.value().meta.systems.front();
    CHECK(layout.from_purify);
    CHECK(layout.page == 0);
    CHECK(layout.band.x == input.band.x);
    CHECK(layout.band.y == input.band.y);
    CHECK(layout.band.width == input.band.width);
    CHECK(layout.band.height == input.band.height);
    CHECK(layout.deg == Catch::Approx(input.deg));
    REQUIRE(layout.rows.size() == input.rows.size());
    for (std::size_t row = 0; row < input.rows.size(); ++row) {
        CHECK(layout.rows[row].kind == input.rows[row].kind);
        REQUIRE(layout.rows[row].lines.size() == input.rows[row].lines.size());
        CHECK(layout.rows[row].lines.front() == Catch::Approx(input.rows[row].lines.front()));
    }
    CHECK_FALSE(result_has_warning(result.value(), "skeleton_systems_missing"));
    CHECK_FALSE(result_has_warning(result.value(), "skeleton_legacy_system_detect"));
    CHECK_FALSE(result_has_warning(result.value(), "layout_conflict"));
}

TEST_CASE("skeleton: 缺 purify systems 的页显式 warning 且不回退整页检测", "[skeleton][p3]") {
    const purify::PurifiedSet set = make_single_system_set(/*with_systems=*/false);
    const auto result = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    // 合成页本身有完整 staff+TAB 线组；若仍保留 legacy find_systems 回退，这里会成功出系统。
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kSkeletonFailed);
    CHECK(result.error().message.find("skeleton_systems_missing") != std::string::npos);
    CHECK(result.error().message.find("page 0") != std::string::npos);
    CHECK(result.error().message.find("page skipped") != std::string::npos);
    CHECK(result.error().message.find("skeleton_legacy_system_detect") == std::string::npos);
}

TEST_CASE("skeleton: polish_system_lines 把 ±1px 偏移的线位拉回，不改 band", "[skeleton][p3]") {
    const purify::PurifiedSet set =
        make_single_system_set(/*with_systems=*/true, /*offset_lines=*/true);
    skeleton::SkeletonOptions options; // polish 默认开
    const auto result = skeleton::build_skeleton(set, options);
    REQUIRE(result.ok());
    REQUIRE(result.value().meta.systems.size() == 1);
    const skeleton::SystemLayout& layout = result.value().meta.systems.front();
    // band/deg 保持 purify 值，不被精修改动。
    CHECK(layout.band.y == 70);
    CHECK(layout.band.height == 190);
    CHECK(layout.deg == Catch::Approx(kDeg));
    REQUIRE(layout.rows.size() == 2);
    for (std::size_t index = 0; index < kStaffRows.size(); ++index) {
        CHECK(layout.rows[0].lines[index] == Catch::Approx(kStaffRows[index]));
    }
    for (std::size_t index = 0; index < kTabRows.size(); ++index) {
        CHECK(layout.rows[1].lines[index] == Catch::Approx(kTabRows[index]));
    }

    // 关掉精修时保留 purify 线位（+1px 偏移原样）。
    skeleton::SkeletonOptions no_polish;
    no_polish.polish_system_lines = false;
    const auto raw = skeleton::build_skeleton(set, no_polish);
    REQUIRE(raw.ok());
    CHECK(raw.value().meta.systems.front().rows[0].lines.front() ==
          Catch::Approx(kStaffRows.front() + 1));
}

TEST_CASE("skeleton: skeleton.json 输出 contract 与 purify 系统证据字段", "[skeleton][p3]") {
    const purify::PurifiedSet set = make_single_system_set(/*with_systems=*/true);
    const auto result = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    REQUIRE(result.ok());
    const common::Json json = skeleton::to_json(result.value());
    REQUIRE(json.contains("contract"));
    CHECK(json["contract"] == "purify_systems_v1");
    REQUIRE(json.contains("systems"));
    const common::Json& system = json["systems"].front();
    CHECK(system.contains("from_purify"));
    CHECK(system["from_purify"] == true);
    CHECK(system.contains("deg_estimated"));
    CHECK(system.contains("merged_from"));
    CHECK(system.contains("merge_confidence"));
}

TEST_CASE("skeleton T15: 旧单 staff+TAB 仍选 bass 目标并保留 legacy 兼容字段",
          "[skeleton][target]") {
    const purify::PurifiedSet set = make_single_system_set(/*with_systems=*/true);
    skeleton::SkeletonOptions options;
    options.input_class = set.report.cls; // 与 build_skeleton 的入口约定一致
    skeleton::SkeletonSession session(options);
    REQUIRE(session.append_window(set.systems).ok());
    const auto window = session.take_window();
    REQUIRE(window.ok());
    REQUIRE(session.finish().ok());
    const skeleton::SkeletonResult& result = session.result();
    CHECK(result.meta.target_track == std::optional<std::string>{"bass"});
    CHECK(result.meta.target_staff == 0);
    // 合成图没有谱号字形 → 唯一 kept staff 走 legacy clef unknown 选择 + warning。
    CHECK(aiaomr::test_support::result_has_warning(result, "target_clef_unknown_legacy"));
    REQUIRE(result.meta.systems.size() == 1);
    const skeleton::SystemLayout& layout = result.meta.systems.front();
    REQUIRE(layout.rows.size() == 2);
    CHECK(layout.rows[0].target);
    CHECK(layout.rows[0].track == "bass");
    CHECK(layout.rows[0].staff == 0);
    CHECK(layout.rows[0].instrument == common::Instrument::kBass);
    CHECK(layout.rows[0].transpose_semitones == -12);
    CHECK_FALSE(layout.rows[1].target);
    CHECK(layout.rows[1].track == "bass");
    CHECK(layout.rows[1].staff == 0);
    CHECK(layout.rows[1].instrument == common::Instrument::kBass);
    REQUIRE_FALSE(result.measures.empty());
    const skeleton::MeasureCrop& measure = result.measures.front();
    // legacy pair 路径保持 rows 为空；compat staff_*/tab_* 仍指向目标 staff/TAB 行。
    CHECK(measure.rows.empty());
    CHECK_FALSE(measure.staff_local_box.empty());
    REQUIRE(window.value().images.size() == window.value().measures.size());
    REQUIRE_FALSE(window.value().images.empty());
    const skeleton::MeasureCropImages& images = window.value().images.front();
    CHECK_FALSE(images.staff_image.empty());
    CHECK_FALSE(images.tab_image.empty());
    CHECK(measure.staff_lines.size() == 5);
    CHECK(measure.tab_lines.size() == 4);
    const skeleton::StaffFrame frame = skeleton::staff_frame_offset(measure);
    CHECK(frame.x == measure.staff_local_box.x);
    CHECK(frame.y == measure.staff_local_box.y);

    const common::Json json = skeleton::to_json(result);
    CHECK(json["meta"]["target_track"] == "bass");
    CHECK(json["meta"]["target_staff"] == 0);
    CHECK(json["systems"][0]["rows"][0]["target"] == true);
    CHECK(json["systems"][0]["rows"][0]["track"] == "bass");
    CHECK(json["systems"][0]["rows"][0]["instrument"] == "bass");
    CHECK(json["systems"][0]["rows"][1]["target"] == false);
    CHECK(json["measures"][0]["rows"].empty());
}
TEST_CASE("skeleton: V 真实系统条 build_skeleton(set) 与 span 入口一致", "[skeleton][system][v]") {
    const purify::PurifiedSet set = purify_v_unit("hanabi");
    REQUIRE(set.pages.size() == 5);
    REQUIRE_FALSE(set.systems.empty());
    skeleton::SkeletonOptions options;
    options.window_pages = 0;
    options.input_class = purify::PurifyClass::kV;
    auto system_result = skeleton::build_skeleton(set.systems, options);
    REQUIRE(system_result.ok());
    auto wrapper_result = skeleton::build_skeleton(set, options);
    REQUIRE(wrapper_result.ok());
    CHECK_FALSE(wrapper_result.value().measures.empty());
    CHECK(common::write_json_string(skeleton::to_json(system_result.value())) ==
          common::write_json_string(skeleton::to_json(wrapper_result.value())));
}
