#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "../../internal.hpp"
#include "../synthetic_page.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace recognition = aiaomr::recognition;
namespace purify = aiaomr::purify;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

// 合成"五线 + TAB"页：行线宽 2px，与 tests/synthetic_page.hpp 的工厂一致。
struct Geometry {
    int width{800};
    int height{320};
    int x0{40};
    int x1{760};
    int staff_top{60};
    int staff_spacing{10};
    int tab_gap{25};
    int tab_spacing{15};
    int tab_strings{4};
    int staff_bottom() const { return staff_top + 4 * staff_spacing; }
    int tab_top() const { return staff_bottom() + tab_gap; }
    int tab_bottom() const { return tab_top() + (tab_strings - 1) * tab_spacing; }
};

common::Image make_page(const Geometry& geometry) {
    common::Image image = skeleton::test::make_rgb(geometry.width, geometry.height);
    for (int line = 0; line < 5; ++line) {
        const int y = geometry.staff_top + line * geometry.staff_spacing;
        skeleton::test::fill_rect(image, geometry.x0, y, geometry.x1 - geometry.x0, 2, 0);
    }
    for (int line = 0; line < geometry.tab_strings; ++line) {
        const int y = geometry.tab_top() + line * geometry.tab_spacing;
        skeleton::test::fill_rect(image, geometry.x0, y, geometry.x1 - geometry.x0, 2, 0);
    }
    return image;
}

// tab_band=true 时竖线贯穿到 TAB 带下沿；false 时只到五线带下沿（部分刻印版）。
void draw_bar(common::Image& image, const Geometry& geometry, int x, bool tab_band = true,
              int thickness = 2) {
    const int y0 = geometry.staff_top - 2;
    const int y1 = (tab_band ? geometry.tab_bottom() : geometry.staff_bottom()) + 2;
    skeleton::test::fill_rect(image, x, y0, thickness, y1 - y0, 0);
}

// 反复圆点：五线带第 1.5/2.5 deg 行（相对五线带首行）。
void draw_repeat_dots(common::Image& image, const Geometry& geometry, int x) {
    const int row1 = geometry.staff_top + 3 * geometry.staff_spacing / 2;
    const int row2 = geometry.staff_top + 5 * geometry.staff_spacing / 2;
    skeleton::test::fill_rect(image, x, row1 - 1, 4, 4, 0);
    skeleton::test::fill_rect(image, x, row2 - 1, 4, 4, 0);
}

std::vector<std::vector<common::Rect>> split_all(const common::Image& image) {
    std::vector<std::vector<common::Rect>> all;
    const common::Rect content{0, 0, image.width, image.height};
    const detail::Gray gray = detail::to_gray(image);
    const double cut = detail::adaptive_cut(gray);
    std::vector<skeleton::SkeletonWarning> warnings;
    for (const detail::SystemCore& system :
         detail::find_systems(gray, 0, warnings)) {
        all.push_back(detail::find_measure_boxes(gray, system, content, cut, warnings));
    }
    return all;
}

bool near(int value, int expected, int tolerance = 2) {
    return std::abs(value - expected) <= tolerance;
}

// 真实页统计：只走 skeleton 本层（find_systems + find_measure_boxes），
// 不依赖 printed/marks/meta 等并行 stream 的中间态。
struct SplitStats {
    int systems{0};
    std::vector<int> page_cells;
};

SplitStats split_pages(const purify::PurifiedSet& set) {
    SplitStats stats;
    stats.page_cells.assign(set.pages.size(), 0);
    std::vector<skeleton::SkeletonWarning> warnings;
    for (std::size_t index = 0; index < set.pages.size(); ++index) {
        const purify::PurifiedPage& page = set.pages[index];
        const detail::Gray gray = detail::to_gray(page.image);
        if (gray.empty()) {
            continue;
        }
        const double cut = detail::adaptive_cut(gray);
        const common::Rect content = common::intersect(
            page.content, common::Rect{0, 0, gray.width, gray.height});
        for (const detail::SystemCore& system :
             detail::find_systems(gray, static_cast<int>(index), warnings)) {
            ++stats.systems;
            stats.page_cells[index] += static_cast<int>(
                detail::find_measure_boxes(gray, system, content, cut, warnings).size());
        }
    }
    return stats;
}

std::optional<std::filesystem::path> env_path(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    return std::filesystem::path(value);
}

}  // namespace

TEST_CASE("measure_split: TAB 贯穿小节线按竖线切格", "[skeleton][measure_split]") {
    Geometry geometry;
    common::Image image = make_page(geometry);
    for (const int x : {40, 280, 520, 760}) {
        draw_bar(image, geometry, x);
    }
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    REQUIRE(systems.front().size() == 3);
    CHECK(near(systems.front()[0].x, 40));
    CHECK(near(systems.front()[0].x1(), 280));
    CHECK(near(systems.front()[1].x, 280));
    CHECK(near(systems.front()[1].x1(), 520));
    CHECK(near(systems.front()[2].x, 520));
    CHECK(near(systems.front()[2].x1(), 760));
    CHECK(systems.front().front().y == systems.front().back().y);
}

TEST_CASE("measure_split: 五线带独有竖线按证据回落五线带", "[skeleton][measure_split]") {
    Geometry geometry;
    common::Image image = make_page(geometry);
    for (const int x : {40, 280, 520, 760}) {
        draw_bar(image, geometry, x, /*tab_band=*/false);
    }
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    REQUIRE(systems.front().size() == 3);
    CHECK(near(systems.front()[0].x, 40));
    CHECK(near(systems.front()[2].x1(), 760));
}

TEST_CASE("measure_split: 粗线/双线合成一条小节线", "[skeleton][measure_split]") {
    Geometry geometry;
    common::Image image = make_page(geometry);
    draw_bar(image, geometry, 40);
    draw_bar(image, geometry, 278, true, 6);   // 6px 粗线仍是一条线
    draw_bar(image, geometry, 520);
    draw_bar(image, geometry, 530);            // 与 520 间距 10px < 1.5deg=15px，同一小节线
    draw_bar(image, geometry, 760);
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    REQUIRE(systems.front().size() == 3);
    CHECK(near(systems.front()[1].x, 280));
    CHECK(near(systems.front()[1].x1(), 525, 3));
}

TEST_CASE("measure_split: 多小节休止粗条与整小节休止不切出假格", "[skeleton][measure_split]") {
    Geometry geometry;
    common::Image image = make_page(geometry);
    for (const int x : {40, 280, 520, 760}) {
        draw_bar(image, geometry, x);
    }
    // 多小节休止：格内一条粗横条 + 谱表上方大号数字轮廓。
    skeleton::test::fill_rect(image, 70, geometry.staff_top + 2 * geometry.staff_spacing - 3,
                              180, 7, 0);
    skeleton::test::fill_rect(image, 150, geometry.staff_top - 34, 18, 26, 0);
    // 整小节休止：格内小横块（不是竖线）。
    skeleton::test::fill_rect(image, 360, geometry.staff_top + 3 * geometry.staff_spacing - 2,
                              20, 5, 0);
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    CHECK(systems.front().size() == 3);
}

TEST_CASE("measure_split: 行首反复 |: 并入 header，不产生假格", "[skeleton][measure_split]") {
    Geometry geometry;
    common::Image image = make_page(geometry);
    draw_bar(image, geometry, 40);
    draw_bar(image, geometry, 105);   // |: 双竖线
    draw_bar(image, geometry, 115);
    draw_repeat_dots(image, geometry, 120);
    for (const int x : {300, 560, 760}) {
        draw_bar(image, geometry, x);
    }
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    REQUIRE(systems.front().size() == 3);
    CHECK(near(systems.front()[0].x, 40));
    CHECK(near(systems.front()[0].x1(), 300));
}

TEST_CASE("measure_split: 行中反复 |: 保留为小节分界", "[skeleton][measure_split]") {
    Geometry geometry;
    common::Image image = make_page(geometry);
    for (const int x : {40, 280}) {
        draw_bar(image, geometry, x);
    }
    draw_bar(image, geometry, 340);
    draw_bar(image, geometry, 350);
    draw_repeat_dots(image, geometry, 355);
    for (const int x : {560, 760}) {
        draw_bar(image, geometry, x);
    }
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    REQUIRE(systems.front().size() == 4);
    CHECK(near(systems.front()[1].x1(), 345, 3));
}

TEST_CASE("measure_split: 短末行按自身宽度切分", "[skeleton][measure_split]") {
    Geometry geometry;
    geometry.height = 620;
    common::Image image = make_page(geometry);
    // 第一系统满宽 3 格。
    for (const int x : {40, 280, 520, 760}) {
        draw_bar(image, geometry, x);
    }
    // 第二系统短行：行线只画到 480，2 格。
    Geometry short_line = geometry;
    short_line.staff_top = 340;
    short_line.x1 = 480;
    for (int line = 0; line < 5; ++line) {
        const int y = short_line.staff_top + line * short_line.staff_spacing;
        skeleton::test::fill_rect(image, 40, y, short_line.x1 - 40, 2, 0);
    }
    for (int line = 0; line < short_line.tab_strings; ++line) {
        const int y = short_line.tab_top() + line * short_line.tab_spacing;
        skeleton::test::fill_rect(image, 40, y, short_line.x1 - 40, 2, 0);
    }
    for (const int x : {40, 270, 480}) {
        draw_bar(image, short_line, x);
    }
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 2);
    CHECK(systems[0].size() == 3);
    REQUIRE(systems[1].size() == 2);
    CHECK(near(systems[1].back().x1(), 480, 3));
}

TEST_CASE("measure_split: 无竖线时单格 + warning", "[skeleton][measure_split]") {
    Geometry geometry;
    const common::Image image = make_page(geometry);
    const common::Rect content{0, 0, image.width, image.height};
    const detail::Gray gray = detail::to_gray(image);
    const double cut = detail::adaptive_cut(gray);
    std::vector<skeleton::SkeletonWarning> warnings;
    const auto systems = detail::find_systems(gray, 0, warnings);
    REQUIRE(systems.size() == 1);
    const auto boxes = detail::find_measure_boxes(gray, systems.front(), content, cut, warnings);
    CHECK(boxes.size() == 1);
    CHECK(!warnings.empty());
    CHECK(warnings.back().code == "no_barlines");
}

TEST_CASE("measure_split: 视频 UI 细竖线不产生假格", "[skeleton][measure_split]") {
    Geometry geometry;
    common::Image image = make_page(geometry);
    for (const int x : {40, 280, 520, 760}) {
        draw_bar(image, geometry, x);
    }
    // 1px 宽的 UI 细线（进度条/高亮框边），真实小节线是 2px。
    skeleton::test::fill_rect(image, 160, geometry.staff_top - 2, 1,
                              geometry.tab_bottom() - geometry.staff_top + 5, 0);
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    CHECK(systems.front().size() == 3);
}

TEST_CASE("measure_split: 右缘终止线只在另一带时补回", "[skeleton][measure_split]") {
    Geometry geometry;
    geometry.width = 780;   // content 右缘贴近行线末端，模拟真实页的 content 框
    common::Image image = make_page(geometry);
    for (const int x : {40, 280, 520}) {
        draw_bar(image, geometry, x);             // 贯穿 TAB 带
    }
    draw_bar(image, geometry, 760, /*tab_band=*/false);   // 终止线只画到五线带
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    // 不补右缘终止线时只有 2 格；补回后 3 格。
    REQUIRE(systems.front().size() == 3);
    CHECK(near(systems.front().back().x1(), 760));
}

TEST_CASE("measure_split: TAB 带被拼缝切断时按不完整 TAB 找回系统", "[skeleton][measure_split]") {
    Geometry geometry;
    geometry.tab_strings = 2;   // 只剩 2 弦（视频拼接缝横切 TAB 带）
    common::Image image = make_page(geometry);
    for (const int x : {40, 280, 520, 760}) {
        draw_bar(image, geometry, x);   // 竖线贯穿到可见 TAB 下沿
    }
    const auto systems = split_all(image);
    REQUIRE(systems.size() == 1);
    REQUIRE(systems.front().size() == 3);
    CHECK(near(systems.front().back().x1(), 760));
}

// 真实页验收：env 设置时跑 assessment P 三单元并核对每页/每系统显示格数；
// 未设置时跳过，保证默认 ctest 离线。
TEST_CASE("measure_split: assessment P 单元显示格数（诊断）", "[skeleton][measure_split][assessment]") {
    const auto assessment = env_path("AIAOMR_ASSESSMENT_DIR");
    const auto output = env_path("AIAOMR_DIAG_OUT");
    if (!assessment) {
        SUCCEED("AIAOMR_ASSESSMENT_DIR 未设置，跳过真实页验收");
        return;
    }
    struct Expect {
        const char* unit;
        int systems;
        std::vector<int> page_cells;
        int total_cells;
    };
    // old_man_and_sea 整页 = 12 个多小节计数格 + 46 个音乐格 = 58 显示格（印刷 1–38 为 17 格）。
    const Expect cases[] = {
        {"kletka", 17, {26, 32, 7}, 65},
        {"night_dancer", 27, {21, 24, 24, 12}, 81},
        {"old_man_and_sea", 18, {58}, 58},
    };
    for (const Expect& expect : cases) {
        const std::filesystem::path images_dir =
            *assessment / "P" / expect.unit / "images";
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(images_dir)) {
            if (entry.is_regular_file()) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());
        REQUIRE(!files.empty());
        std::vector<common::Image> images;
        for (const auto& file : files) {
            auto decoded = common::decode_image(file);
            REQUIRE(decoded.ok());
            images.push_back(decoded.take());
        }
        recognition::ImageProfile profile;
        profile.cls = recognition::InputClass::kP;
        purify::PurifyOptions options;
        options.max_side_px = 8192;      // 与 CLI P 流程一致
        options.enable_denoise = false;
        options.min_deskew_deg = 2.0;
        for (const auto& file : files) {
            options.source_ids.push_back(file.filename().string());
        }
        auto purified = purify::purify(
            std::span<const common::Image>(images.data(), images.size()), profile, options);
        REQUIRE(purified.ok());
        const SplitStats stats = split_pages(purified.value());
        INFO("unit=" << expect.unit);
        CHECK(stats.systems == expect.systems);
        CHECK(stats.page_cells == expect.page_cells);
        int total_cells = 0;
        for (const int cells : stats.page_cells) {
            total_cells += cells;
        }
        CHECK(total_cells == expect.total_cells);
        if (output) {
            std::filesystem::create_directories(*output);
            common::Json json;
            json["unit"] = expect.unit;
            json["systems"] = stats.systems;
            json["cells"] = stats.page_cells;
            json["total_cells"] = total_cells;
            std::ofstream stream(*output / (std::string(expect.unit) + ".cells.json"),
                                 std::ios::binary);
            stream << common::write_json_string(json) << "\n";
        }
    }
}

// V/hanabi 验收：4 帧视频截图 → purify 默认 system_stitch 出 2 页（2560x3776、2560x1592）。
// 期望 13 系统 / 69 显示格（page0 9 系统 49 格、page1 4 系统 20 格），
// 与 truth 107 小节 - 43 个休止小节 + 5 个多小节计数格 = 69 一致。
TEST_CASE("measure_split: assessment V hanabi 显示格数（诊断）",
          "[skeleton][measure_split][assessment]") {
    const auto assessment = env_path("AIAOMR_ASSESSMENT_DIR");
    const auto output = env_path("AIAOMR_DIAG_OUT");
    if (!assessment) {
        SUCCEED("AIAOMR_ASSESSMENT_DIR 未设置，跳过 V/hanabi 真实页验收");
        return;
    }
    const std::filesystem::path images_dir = *assessment / "V" / "hanabi" / "images";
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(images_dir)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    REQUIRE(!files.empty());
    std::vector<common::Image> images;
    for (const auto& file : files) {
        auto decoded = common::decode_image(file);
        REQUIRE(decoded.ok());
        images.push_back(decoded.take());
    }
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kV;
    purify::PurifyOptions options;   // V 默认：configs/purify.toml + 系统带拼接三开关
    options.stitch_gaps = true;
    options.clean_video_ui = true;
    options.system_stitch = true;
    for (const auto& file : files) {
        options.source_ids.push_back(file.filename().string());
    }
    auto purified = purify::purify(
        std::span<const common::Image>(images.data(), images.size()), profile, options);
    REQUIRE(purified.ok());
    const SplitStats stats = split_pages(purified.value());
    CHECK(stats.systems == 13);
    CHECK(stats.page_cells == std::vector<int>{49, 20});
    int total_cells = 0;
    for (const int cells : stats.page_cells) {
        total_cells += cells;
    }
    CHECK(total_cells == 69);
    if (output) {
        std::filesystem::create_directories(*output);
        common::Json json;
        json["unit"] = "hanabi";
        json["systems"] = stats.systems;
        json["cells"] = stats.page_cells;
        json["total_cells"] = total_cells;
        std::ofstream stream(*output / "hanabi.cells.json", std::ios::binary);
        stream << common::write_json_string(json) << "\n";
    }
}

