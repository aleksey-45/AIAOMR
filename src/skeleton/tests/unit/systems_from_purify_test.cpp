// skeleton 系统消费：只消费 purify systems[]（无 legacy 整页检测回退）；缺 systems 的页显式
// warning 并跳过；警告口径、行线精修、dump 字段。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "assertions.hpp"

namespace skeleton = aiaomr::skeleton;
namespace purify = aiaomr::purify;
namespace common = aiaomr::common;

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

bool has_warning(const skeleton::SkeletonResult& result, std::string_view code) {
    return aiaomr::test_support::result_has_warning(result, code);
}

std::vector<std::string> warning_messages(const skeleton::SkeletonResult& result,
                                          std::string_view code) {
    std::vector<std::string> messages;
    for (const skeleton::SkeletonWarning& warning : result.warnings) {
        if (warning.code == code) {
            messages.push_back(warning.message);
        }
    }
    return messages;
}

} // namespace

TEST_CASE("skeleton: 消费 purify systems（band/rows/from_purify 与输入一致）", "[skeleton][p3]") {
    purify::PurifiedSet set;
    const purify::PurifiedPage page = make_page(0, /*with_systems=*/true);
    const purify::ScoreSystem input = page.systems.front();
    set.pages.push_back(page);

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
    CHECK_FALSE(layout.deg_estimated);
    CHECK(layout.merged_from.empty());
    CHECK(layout.merge_confidence == Catch::Approx(1.0));
    CHECK_FALSE(has_warning(result.value(), "skeleton_systems_missing"));
    CHECK_FALSE(has_warning(result.value(), "skeleton_legacy_system_detect"));
    CHECK_FALSE(has_warning(result.value(), "layout_conflict"));
}

TEST_CASE("skeleton: layout_rows 与 purify rows 冲突时记 layout_conflict 并以 purify 为准",
          "[skeleton][p3]") {
    purify::PurifiedSet set;
    set.pages.push_back(make_page(0, /*with_systems=*/true));
    skeleton::SkeletonOptions options;
    options.layout_rows = {skeleton::RowKind::kTab, skeleton::RowKind::kStaff}; // 故意反序
    const auto result = skeleton::build_skeleton(set, options);
    REQUIRE(result.ok());
    CHECK(has_warning(result.value(), "layout_conflict"));
    REQUIRE(result.value().meta.systems.size() == 1);
    const auto& rows = result.value().meta.systems.front().rows;
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].kind == skeleton::RowKind::kStaff);
    CHECK(rows[1].kind == skeleton::RowKind::kTab);
}

TEST_CASE("skeleton: 缺 purify systems 的页显式 warning 且不回退整页检测", "[skeleton][p3]") {
    purify::PurifiedSet set;
    set.pages.push_back(make_page(0, /*with_systems=*/false));
    const auto result = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    // 合成页本身有完整 staff+TAB 线组；若仍保留 legacy find_systems 回退，这里会成功出系统。
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kSkeletonFailed);
    CHECK(result.error().message.find("skeleton_systems_missing") != std::string::npos);
    CHECK(result.error().message.find("page 0") != std::string::npos);
    CHECK(result.error().message.find("page skipped") != std::string::npos);
    CHECK(result.error().message.find("skeleton_legacy_system_detect") == std::string::npos);
}

TEST_CASE("skeleton: 混合页只跳过缺 systems 的页并显式 warning（不回退）", "[skeleton][p3]") {
    purify::PurifiedSet mixed;
    mixed.pages.push_back(make_page(0, /*with_systems=*/true));
    mixed.pages.push_back(make_page(1, /*with_systems=*/false));
    const auto mixed_result = skeleton::build_skeleton(mixed, skeleton::SkeletonOptions{});
    REQUIRE(mixed_result.ok());
    // 缺 systems 的第 2 页被跳过：旧回退会给它再补一条 from_purify=false 的系统。
    REQUIRE(mixed_result.value().meta.systems.size() == 1);
    CHECK(mixed_result.value().meta.systems.front().from_purify);
    CHECK(mixed_result.value().meta.systems.front().page == 0);
    for (const skeleton::MeasureCrop& measure : mixed_result.value().measures) {
        CHECK(measure.page == 0);
    }
    const std::vector<std::string> missing =
        warning_messages(mixed_result.value(), "skeleton_systems_missing");
    REQUIRE(missing.size() == 1);
    CHECK(missing.front().find("page 1") != std::string::npos);
    CHECK(missing.front().find("page skipped") != std::string::npos);
    CHECK_FALSE(has_warning(mixed_result.value(), "skeleton_legacy_system_detect"));

    // 只有缺 systems 的页时没有可产出的 system：warning 进 Error 消息，不静默。
    purify::PurifiedSet empty;
    empty.pages.push_back(make_page(0, /*with_systems=*/false));
    empty.pages.push_back(make_page(1, /*with_systems=*/false));
    const auto empty_result = skeleton::build_skeleton(empty, skeleton::SkeletonOptions{});
    REQUIRE_FALSE(empty_result.ok());
    CHECK(empty_result.error().message.find("skeleton_systems_missing") != std::string::npos);
    CHECK(empty_result.error().message.find("page 1") != std::string::npos);
}

TEST_CASE("skeleton: polish_system_lines 把 ±1px 偏移的线位拉回，不改 band", "[skeleton][p3]") {
    purify::PurifiedSet set;
    set.pages.push_back(make_page(0, /*with_systems=*/true, /*offset_lines=*/true));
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
    purify::PurifiedSet set;
    set.pages.push_back(make_page(0, /*with_systems=*/true));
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
