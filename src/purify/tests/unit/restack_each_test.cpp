#include "catch_amalgamated.hpp"

#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../../system/restack.hpp"
#include "image.hpp"

namespace {

namespace common = aiaomr::common;
namespace test_support = aiaomr::test_support;

using aiaomr::purify::PurifiedPage;
using aiaomr::purify::RowLine;
using aiaomr::purify::ScoreSystem;
using aiaomr::purify::detail::restack_systems;
using aiaomr::purify::detail::restack_systems_each;
using aiaomr::purify::detail::RestackedPage;
using aiaomr::purify::detail::RestackParams;
using test_support::blank_rgb;
using test_support::fill_rect;

constexpr int kDeg = 20;

ScoreSystem make_system(int index, int page, int y, int height) {
    ScoreSystem system;
    system.index = index;
    system.page = page;
    system.source_page = page;
    system.deg = static_cast<float>(kDeg);
    system.band = common::Rect{10, y, 80, height};
    system.core = common::Rect{10, y + 5, 80, height - 10};
    RowLine row;
    row.kind = common::RowKind::kStaff;
    row.lines = {static_cast<float>(y + 5), static_cast<float>(y + 10)};
    system.rows = {row};
    return system;
}

PurifiedPage make_page(int index, int width, int height, const std::string& source_id,
                       std::vector<ScoreSystem> systems) {
    PurifiedPage page;
    page.index = index;
    page.image = blank_rgb(width, height);
    fill_rect(page.image, common::Rect{10, 10, 80, 20}, static_cast<uint8_t>(index + 1));
    page.mask.width = width;
    page.mask.height = height;
    page.mask.bits.assign(static_cast<std::size_t>(width) * height, 0);
    page.source_id = source_id;
    page.systems = std::move(systems);
    return page;
}

void check_system_equal(const ScoreSystem& expected, const ScoreSystem& actual) {
    CHECK(actual.index == expected.index);
    CHECK(actual.page == expected.page);
    CHECK(actual.source_page == expected.source_page);
    CHECK(actual.band.x == expected.band.x);
    CHECK(actual.band.y == expected.band.y);
    CHECK(actual.band.width == expected.band.width);
    CHECK(actual.band.height == expected.band.height);
    CHECK(actual.core.y == expected.core.y);
    REQUIRE(actual.rows.size() == expected.rows.size());
    REQUIRE(actual.rows[0].lines.size() == expected.rows[0].lines.size());
    CHECK(actual.rows[0].lines[0] == expected.rows[0].lines[0]);
}

RestackParams two_page_params() {
    RestackParams params;
    params.gap_deg = 2.0;
    params.margin_deg = 1.2;
    params.max_side_px = 150; // 一页最多两条 30 高 band（24+30+40+30+24=148）。
    return params;
}

} // namespace

TEST_CASE("restack_systems_each: 与批量逐字节一致，源页用完即释放且保留元数据",
          "[purify][system][restack]") {
    auto build = [](int mask_x) {
        std::vector<PurifiedPage> pages;
        pages.push_back(make_page(0, 120, 200, "p0", {}));
        // page0：两条系统全部落在输出页 0；page1：一条系统落在输出页 1。
        pages[0].systems = {make_system(1, 0, 10, 30), make_system(2, 0, 60, 30)};
        pages.push_back(make_page(1, 100, 200, "p1", {make_system(3, 1, 10, 30)}));
        if (mask_x > 0) {
            pages[0].mask.bits[0] = 255;
        }
        return pages;
    };
    const RestackParams params = two_page_params();
    std::vector<PurifiedPage> batch_pages = build(0);
    std::vector<aiaomr::purify::PurifyWarning> batch_warnings;
    auto batch = restack_systems(batch_pages, params, batch_warnings);
    REQUIRE(batch.ok());
    REQUIRE(batch.value().size() == 2);

    std::vector<PurifiedPage> each_pages = build(1);
    std::vector<aiaomr::purify::PurifyWarning> each_warnings;
    std::vector<RestackedPage> emitted;
    std::vector<int> live_after_sink;
    auto each = restack_systems_each(each_pages, params, each_warnings, [&](RestackedPage&& page) {
        emitted.push_back(std::move(page));
        // 进入 sink 时：已搬完的源页像素已释放，尚未用到的源页仍完好。
        live_after_sink.push_back((each_pages[0].image.empty() ? 0 : 1) +
                                  (each_pages[1].image.empty() ? 0 : 1));
    });
    REQUIRE(each.ok());
    REQUIRE(emitted.size() == batch.value().size());
    REQUIRE(each_warnings.size() == batch_warnings.size());

    // 输出页 0 只用到 page0：此时 page0 已释放，page1 仍未用；输出页 1 后两页都释放。
    REQUIRE(live_after_sink.size() == 2);
    CHECK(live_after_sink[0] == 1);
    CHECK(live_after_sink[1] == 0);

    for (std::size_t index = 0; index < emitted.size(); ++index) {
        const RestackedPage& expected = batch.value()[index];
        const RestackedPage& actual = emitted[index];
        CHECK(actual.image.width == expected.image.width);
        CHECK(actual.image.height == expected.image.height);
        CHECK(actual.image.channels == expected.image.channels);
        CHECK(actual.image.pixels == expected.image.pixels);
        REQUIRE(actual.systems.size() == expected.systems.size());
        for (std::size_t system = 0; system < actual.systems.size(); ++system) {
            check_system_equal(expected.systems[system], actual.systems[system]);
        }
    }
    // 源页像素/掩码已释放，但 source_id 等元数据仍保留（重排页 source_id 从这里读）。
    for (const PurifiedPage& page : each_pages) {
        CHECK(page.image.empty());
        CHECK(page.mask.empty());
    }
    CHECK(each_pages[0].source_id == "p0");
    CHECK(each_pages[1].source_id == "p1");
}

TEST_CASE("restack_systems_each: 坏带在任何搬像素前报错且源页保持原样",
          "[purify][system][restack]") {
    std::vector<PurifiedPage> pages;
    pages.push_back(make_page(0, 120, 200, "p0", {make_system(1, 0, 10, 30)}));
    pages.push_back(make_page(1, 120, 200, "p1", {make_system(2, 1, 10, 30)}));
    pages[1].systems[0].deg = 0.0f; // 非正 deg：不可搬运。
    const auto original_bits = pages[1].mask.bits;

    int sink_calls = 0;
    std::vector<aiaomr::purify::PurifyWarning> warnings;
    auto result = restack_systems_each(pages, two_page_params(), warnings,
                                       [&](RestackedPage&&) { ++sink_calls; });
    CHECK(!result.ok());
    CHECK(sink_calls == 0);
    // 校验失败发生在搬像素之前：源页像素/掩码/系统原样保留。
    CHECK(!pages[0].image.empty());
    CHECK(!pages[1].image.empty());
    CHECK(pages[1].mask.bits == original_bits);
    REQUIRE(pages[0].systems.size() == 1);
    CHECK(pages[1].systems.size() == 1);
}
