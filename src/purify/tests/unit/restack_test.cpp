#include "catch_amalgamated.hpp"

#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../evidence/serialize.hpp"
#include "../../system/restack.hpp"

namespace {

namespace common = aiaomr::common;

using aiaomr::purify::PurifiedPage;
using aiaomr::purify::PurifiedSet;
using aiaomr::purify::RowLine;
using aiaomr::purify::ScoreSystem;
using aiaomr::purify::detail::RestackParams;
using aiaomr::purify::detail::restack_systems;
using aiaomr::purify::detail::to_systems_json;

// 测试图统一用固定 deg，页首/页尾留白 = round(1.2×deg) = 24，带间空白 = round(2.0×deg) = 40。
constexpr int kDeg = 20;
constexpr int kMarginPx = 24;
constexpr int kGapPx = 40;

common::Image blank_rgb(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    return image;
}

// 把矩形涂成同一灰度（RGB 三通道同值），用来验证“搬的是 band 内像素”。
void fill_rect(common::Image& image, const common::Rect& rect, uint8_t value) {
    for (int y = rect.y; y < rect.y1(); ++y) {
        for (int x = rect.x; x < rect.x1(); ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = value;
            pixel[1] = value;
            pixel[2] = value;
        }
    }
}

bool row_is_white(const common::Image& image, int y) {
    for (int x = 0; x < image.width; ++x) {
        const uint8_t* pixel = image.pixel(x, y);
        if (pixel[0] != 255 || pixel[1] != 255 || pixel[2] != 255) {
            return false;
        }
    }
    return true;
}

ScoreSystem make_system(int index, int page, const common::Rect& band, const common::Rect& core,
                        std::vector<RowLine> rows) {
    ScoreSystem system;
    system.index = index;
    system.page = page;
    system.band = band;
    system.core = core;
    system.deg = static_cast<float>(kDeg);
    system.rows = std::move(rows);
    system.source_page = page;
    return system;
}

PurifiedPage make_page(int index, common::Image image, std::vector<ScoreSystem> systems) {
    PurifiedPage page;
    page.index = index;
    page.image = std::move(image);
    page.systems = std::move(systems);
    return page;
}

RestackParams default_params() {
    RestackParams params;
    params.gap_deg = 2.0;
    params.margin_deg = 1.2;
    params.max_side_px = 4000;
    return params;
}

RowLine staff_row(std::initializer_list<float> lines) {
    RowLine row;
    row.kind = common::RowKind::kStaff;
    row.lines.assign(lines.begin(), lines.end());
    return row;
}

}  // namespace

TEST_CASE("restack: 两页各一条系统按页顺序堆叠并平移坐标", "[purify][system][restack]") {
    common::Image first = blank_rgb(120, 200);
    fill_rect(first, common::Rect{10, 10, 80, 30}, 0);
    common::Image second = blank_rgb(100, 200);
    fill_rect(second, common::Rect{20, 50, 60, 40}, 0);

    std::vector<PurifiedPage> pages;
    pages.push_back(make_page(
        0, std::move(first),
        {make_system(1, 0, common::Rect{10, 10, 80, 30}, common::Rect{10, 15, 80, 20},
                     {staff_row({15.0f, 20.0f, 25.0f})})}));
    pages.push_back(make_page(
        1, std::move(second),
        {make_system(2, 1, common::Rect{20, 50, 60, 40}, common::Rect{20, 55, 60, 30},
                     {staff_row({55.0f, 60.0f, 65.0f})})}));

    std::vector<aiaomr::purify::PurifyWarning> warnings;
    auto restacked = restack_systems(pages, default_params(), warnings);
    REQUIRE(restacked.ok());
    const auto& output = restacked.value();
    REQUIRE(output.size() == 1);
    CHECK(warnings.empty());

    // 宽取各源页最大宽；高 = 页首留白 + 两条带 + 带间空白 + 页尾留白。
    const common::Image& image = output[0].image;
    CHECK(image.width == 120);
    CHECK(image.height == kMarginPx + 30 + kGapPx + 40 + kMarginPx);
    CHECK(image.channels == 3);

    REQUIRE(output[0].systems.size() == 2);
    const ScoreSystem& first_system = output[0].systems[0];
    CHECK(first_system.index == 1);
    CHECK(first_system.page == 0);
    CHECK(first_system.source_page == 0);
    CHECK(first_system.band.x == 10);
    CHECK(first_system.band.y == kMarginPx);
    CHECK(first_system.band.width == 80);
    CHECK(first_system.band.height == 30);
    CHECK(first_system.core.y == kMarginPx + 5);
    REQUIRE(first_system.rows.size() == 1);
    REQUIRE(first_system.rows[0].lines.size() == 3);
    CHECK(first_system.rows[0].lines[0] == 29.0f);
    CHECK(first_system.rows[0].lines[2] == 39.0f);

    const ScoreSystem& second_system = output[0].systems[1];
    CHECK(second_system.index == 2);
    CHECK(second_system.page == 1);
    CHECK(second_system.band.x == 20);
    CHECK(second_system.band.y == kMarginPx + 30 + kGapPx);
    CHECK(second_system.band.width == 60);
    CHECK(second_system.band.height == 40);
    CHECK(second_system.core.y == kMarginPx + 30 + kGapPx + 5);
    CHECK(second_system.rows[0].lines[0] == kMarginPx + 30 + kGapPx + 5);

    // 像素：band 内原样搬，band 外/带间保持白底。
    CHECK(image.pixel(10, kMarginPx)[0] == 0);
    CHECK(image.pixel(10, kMarginPx - 1)[0] == 255);
    CHECK(row_is_white(image, kMarginPx + 30));
    CHECK(row_is_white(image, kMarginPx + 30 + kGapPx - 1));
    CHECK(image.pixel(20, kMarginPx + 30 + kGapPx)[0] == 0);
    CHECK(image.pixel(79, kMarginPx + 30 + kGapPx)[0] == 0);
    CHECK(image.pixel(80, kMarginPx + 30 + kGapPx)[0] == 255);
    CHECK(row_is_white(image, image.height - 1));
}

TEST_CASE("restack: 超 max_side_px 只在带之间换页且不切断 band", "[purify][system][restack]") {
    common::Image source = blank_rgb(120, 400);
    fill_rect(source, common::Rect{10, 10, 80, 30}, 10);
    fill_rect(source, common::Rect{10, 60, 80, 30}, 20);
    fill_rect(source, common::Rect{10, 110, 80, 30}, 30);
    std::vector<PurifiedPage> pages;
    pages.push_back(
        make_page(0, std::move(source),
                  {make_system(1, 0, common::Rect{10, 10, 80, 30}, common::Rect{10, 15, 80, 20},
                               {staff_row({15.0f, 20.0f})}),
                   make_system(2, 0, common::Rect{10, 60, 80, 30}, common::Rect{10, 65, 80, 20},
                               {staff_row({65.0f, 70.0f})}),
                   make_system(3, 0, common::Rect{10, 110, 80, 30},
                               common::Rect{10, 115, 80, 20}, {staff_row({115.0f, 120.0f})})}));

    // 一页最多放两条：24+30+40+30+24 = 148 <= 150，第三条 164+30+24 = 218 > 150。
    RestackParams params = default_params();
    params.max_side_px = 150;
    std::vector<aiaomr::purify::PurifyWarning> warnings;
    auto restacked = restack_systems(pages, params, warnings);
    REQUIRE(restacked.ok());
    const auto& output = restacked.value();
    REQUIRE(output.size() == 2);
    CHECK(warnings.empty());

    // 第一页两条带完整且按原顺序；第二页一条带，页高 78。
    CHECK(output[0].image.width == 120);
    CHECK(output[0].image.height == 148);
    REQUIRE(output[0].systems.size() == 2);
    CHECK(output[0].systems[0].band.y == kMarginPx);
    CHECK(output[0].systems[0].band.height == 30);
    CHECK(output[0].systems[1].band.y == kMarginPx + 30 + kGapPx);
    CHECK(output[0].systems[1].band.height == 30);
    CHECK(output[1].image.height == 78);
    REQUIRE(output[1].systems.size() == 1);
    CHECK(output[1].systems[0].band.y == kMarginPx);
    CHECK(output[1].systems[0].band.height == 30);
    // 换页不切断 band：每条带高仍是 30，像素按源值搬过来。
    CHECK(output[0].image.pixel(10, kMarginPx)[0] == 10);
    CHECK(output[0].image.pixel(10, kMarginPx + 30 + kGapPx)[0] == 20);
    CHECK(output[1].image.pixel(10, kMarginPx)[0] == 30);
    CHECK(output[1].image.pixel(10, kMarginPx + 29)[0] == 30);
}

TEST_CASE("restack: 单带高于 max_side_px 时整条保留并记 overflow", "[purify][system][restack]") {
    common::Image source = blank_rgb(100, 400);
    fill_rect(source, common::Rect{10, 10, 80, 150}, 0);
    fill_rect(source, common::Rect{10, 200, 80, 30}, 0);
    std::vector<PurifiedPage> pages;
    pages.push_back(
        make_page(0, std::move(source),
                  {make_system(1, 0, common::Rect{10, 10, 80, 150},
                               common::Rect{10, 15, 80, 140}, {staff_row({15.0f, 20.0f})}),
                   make_system(2, 0, common::Rect{10, 200, 80, 30},
                               common::Rect{10, 205, 80, 20}, {staff_row({205.0f, 210.0f})})}));

    RestackParams params = default_params();
    params.max_side_px = 100;
    std::vector<aiaomr::purify::PurifyWarning> warnings;
    auto restacked = restack_systems(pages, params, warnings);
    REQUIRE(restacked.ok());
    const auto& output = restacked.value();
    REQUIRE(output.size() == 2);

    // 溢出带不缩放、完整保留，独占一页（高 = 24+150+24 = 198）；下一条换页。
    CHECK(output[0].image.height == 198);
    REQUIRE(output[0].systems.size() == 1);
    CHECK(output[0].systems[0].band.y == kMarginPx);
    CHECK(output[0].systems[0].band.height == 150);
    CHECK(output[0].image.pixel(10, kMarginPx)[0] == 0);
    CHECK(output[0].image.pixel(10, kMarginPx + 149)[0] == 0);
    CHECK(output[1].systems[0].band.y == kMarginPx);

    // 带级告警 + 页高告警（页高 198 超过 max_side 100）各一条。
    REQUIRE(warnings.size() == 2);
    CHECK(warnings[0].code == "restack_band_overflow");
    CHECK(warnings[0].message.find("band height 150") != std::string::npos);
    REQUIRE(warnings[0].where.has_value());
    CHECK(warnings[0].where->height == 150);
    CHECK(warnings[1].code == "restack_band_overflow");
    CHECK(warnings[1].message.find("page 0 height 198") != std::string::npos);
}

TEST_CASE("restack: 带高加留白超 max_side_px 也算溢出并独占一页", "[purify][system][restack]") {
    // band 100 <= max_side 140，但加 2×24 px 页留白 = 148 已超上限；应按溢出处理：
    // 不缩放、独占一页，并同时报带级与页高两条告警（G5：不能静默越限）。
    common::Image source = blank_rgb(120, 300);
    fill_rect(source, common::Rect{10, 10, 80, 100}, 0);
    std::vector<PurifiedPage> pages;
    pages.push_back(make_page(0, std::move(source),
                              {make_system(1, 0, common::Rect{10, 10, 80, 100},
                                           common::Rect{10, 15, 80, 90},
                                           {staff_row({15.0f, 20.0f})})}));

    RestackParams params = default_params();
    params.max_side_px = 140;
    std::vector<aiaomr::purify::PurifyWarning> warnings;
    auto restacked = restack_systems(pages, params, warnings);
    REQUIRE(restacked.ok());
    const auto& output = restacked.value();
    REQUIRE(output.size() == 1);
    CHECK(output[0].image.height == kMarginPx + 100 + kMarginPx);
    REQUIRE(output[0].systems.size() == 1);
    CHECK(output[0].systems[0].band.y == kMarginPx);
    CHECK(output[0].systems[0].band.height == 100);
    CHECK(output[0].systems[0].rows[0].lines[0] == kMarginPx + 5.0f);

    REQUIRE(warnings.size() == 2);
    CHECK(warnings[0].code == "restack_band_overflow");
    CHECK(warnings[0].message.find("band height 100") != std::string::npos);
    CHECK(warnings[0].message.find("plus 48 px page margins") != std::string::npos);
    CHECK(warnings[1].code == "restack_band_overflow");
    CHECK(warnings[1].message.find("page 0 height 148") != std::string::npos);
}

TEST_CASE("restack: 空输入返回空结果，坏几何返回错误", "[purify][system][restack]") {
    std::vector<aiaomr::purify::PurifyWarning> warnings;
    auto empty = restack_systems(std::span<const PurifiedPage>{}, default_params(), warnings);
    CHECK(empty.ok());
    CHECK(empty.value().empty());

    // 有系统但页图空：不静默丢小节，返回 kPurifyFailed。
    PurifiedPage broken;
    broken.index = 0;
    broken.systems.push_back(make_system(1, 0, common::Rect{0, 0, 10, 10},
                                         common::Rect{0, 2, 10, 6}, {staff_row({2.0f})}));
    auto failed = restack_systems(std::span<const PurifiedPage>(&broken, 1), default_params(),
                                  warnings);
    REQUIRE_FALSE(failed.ok());
    CHECK(failed.error().code == common::ErrorCode::kPurifyFailed);

    // deg <= 0 的带不可排（无法按 deg 算留白），同样返回错误。
    PurifiedPage bad_deg = make_page(0, blank_rgb(50, 50),
                                     {make_system(1, 0, common::Rect{0, 0, 40, 10},
                                                  common::Rect{0, 2, 40, 6}, {staff_row({2.0f})})});
    bad_deg.systems[0].deg = 0.0f;
    auto bad_degs = restack_systems(std::span<const PurifiedPage>(&bad_deg, 1), default_params(),
                                    warnings);
    REQUIRE_FALSE(bad_degs.ok());
    CHECK(bad_degs.error().code == common::ErrorCode::kPurifyFailed);
}

TEST_CASE("purify systems.json: 字段与契约示例一致且输出确定", "[purify][system][json]") {
    PurifiedSet set;
    PurifiedPage page;
    page.index = 0;
    page.image = blank_rgb(2700, 3719);
    page.restacked = true;
    page.layout = {common::RowKind::kStaff, common::RowKind::kTab};
    ScoreSystem system;
    system.index = 1;
    system.page = 0;
    system.band = common::Rect{339, 41, 2027, 233};    // → [339,41,2366,274]
    system.core = common::Rect{339, 96, 2027, 136};    // → [339,96,2366,232]
    system.deg = 17.1f;
    system.deg_estimated = false;
    system.layout_inferred = true;
    RowLine staff;
    staff.kind = common::RowKind::kStaff;
    staff.lines = {96.0f, 113.0f, 130.0f, 147.0f, 164.0f};
    RowLine tab;
    tab.kind = common::RowKind::kTab;
    tab.lines = {206.0f, 231.0f, 256.0f, 281.0f};
    system.rows = {staff, tab};
    system.source_page = 0;
    system.merged_from = {aiaomr::purify::MergePart{0, 10, 40}};
    system.merge_confidence = 0.93;
    page.systems.push_back(system);
    set.pages.push_back(page);

    // 无系统的页面：layout_inferred 必须为 false。
    PurifiedPage empty_page;
    empty_page.index = 1;
    empty_page.image = blank_rgb(100, 100);
    set.pages.push_back(empty_page);

    const common::Json json = to_systems_json(set);
    CHECK(json.size() == 2);
    CHECK(json["schema_version"] == 1);
    REQUIRE(json["pages"].size() == 2);

    const common::Json& entry = json["pages"][0];
    CHECK(entry["page"] == 0);
    CHECK(entry["image"]["width"] == 2700);
    CHECK(entry["image"]["height"] == 3719);
    CHECK(entry["restacked"] == true);
    CHECK(entry["layout"] == common::Json::array({"staff", "tab"}));
    CHECK(entry["layout_inferred"] == true);

    const common::Json& item = entry["systems"][0];
    CHECK(item.size() == 10);
    CHECK(item["index"] == 1);
    CHECK(item["band"] == common::Json::array({339, 41, 2366, 274}));
    CHECK(item["core"] == common::Json::array({339, 96, 2366, 232}));
    CHECK(item["deg"].get<double>() == Catch::Approx(17.1).epsilon(0.001));
    CHECK(item["deg_estimated"] == false);
    CHECK(item["missing_rows"].empty());
    REQUIRE(item["rows"].size() == 2);
    CHECK(item["rows"][0]["kind"] == "staff");
    CHECK(item["rows"][0]["lines"].size() == 5);
    CHECK(item["rows"][1]["kind"] == "tab");
    CHECK(item["rows"][1]["lines"].size() == 4);
    CHECK(item["source_page"] == 0);
    REQUIRE(item["merged_from"].size() == 1);
    CHECK(item["merged_from"][0] == common::Json{{"frame", 0}, {"y0", 10}, {"y1", 40}});
    CHECK(item["merge_confidence"].get<double>() == Catch::Approx(0.93));

    CHECK(json["pages"][1]["systems"].empty());
    CHECK(json["pages"][1]["layout_inferred"] == false);

    // 确定性：同一对象序列化两次逐字节相同（字段顺序由 nlohmann 排序保证）。
    CHECK(common::write_json_string(json) == common::write_json_string(to_systems_json(set)));
}
