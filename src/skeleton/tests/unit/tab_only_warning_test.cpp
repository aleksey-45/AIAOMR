// P0-15：TAB-only 系统不静默失败（不猜小节切分）。
// - 混合页里被跳过的 TAB-only 系统：每条都记含 page/system 的 tab_only_unsupported warning；
// - 整页 TAB-only：仍然失败，但 Error 消息带 tab_only_unsupported 根因（build 拼 warnings）。
// 无 TAB 语义不变：不产 measure，不改 writers/measure。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../api/internal.hpp"
#include "../../internal/image.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::skeleton::detail;
namespace purification = aiaomr::purify;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;

namespace {

detail::ConsumedSystem make_tab_only_system(int page, int top) {
    detail::ConsumedSystem consumed;
    consumed.from_purify = true;
    consumed.band = common::Rect{0, top, 400, 120};
    detail::SystemCore& core = consumed.core;
    core.page = page;
    core.top = top;
    core.bottom = top + 120;
    core.deg = 13.0f;
    skeleton::SystemRow tab;
    tab.kind = skeleton::RowKind::kTab;
    tab.lines = {static_cast<float>(top + 20), static_cast<float>(top + 40),
                 static_cast<float>(top + 60), static_cast<float>(top + 80)};
    core.tab_lines = tab.lines;
    core.rows.push_back(std::move(tab));
    return consumed;
}

} // namespace

TEST_CASE("skeleton TAB-only: 混合页跳过系统记 page/system 根因 warning", "[skeleton][tab-only]") {
    skeleton::SkeletonResult result;
    skeleton::SkeletonOptions options;
    purification::PurifiedPage purified_page; // 仅作保证非空指针（此处不需要像素）
    detail::PageRuntime page;
    page.page = &purified_page;
    page.page_index = 1; // 页面编号 1 起 → page 2
    detail::SystemPlan plan;
    plan.page_index = 1;
    plan.consumed = make_tab_only_system(1, 100);

    std::vector<detail::HeaderRef> headers;
    std::vector<skeleton::SignatureGlyph> glyphs;
    int system_index = 0;
    int measure_index = 0;
    int expected_printed = 0;
    detail::process_system_plan(plan, page, 0, 0, options, result, headers, glyphs, system_index,
                                measure_index, expected_printed);

    REQUIRE(system_index == 1);
    CHECK(result.measures.empty());
    // 混合页保留 layout（旧行为：systems 表有该行、measures 无该行），只是不再静默。
    REQUIRE(result.meta.systems.size() == 1);
    CHECK(result.meta.systems.front().index == 1);
    const auto found = std::find_if(result.warnings.begin(), result.warnings.end(),
                                    [](const skeleton::SkeletonWarning& warning) {
                                        return warning.code == "tab_only_unsupported";
                                    });
    REQUIRE(found != result.warnings.end());
    CHECK(found->message.find("page 2") != std::string::npos);
    CHECK(found->message.find("system 1") != std::string::npos);
    CHECK(found->message.find("TAB-only") != std::string::npos);
}

TEST_CASE("skeleton TAB-only: 整页 TAB-only 失败消息带根因 warning", "[skeleton][tab-only]") {
    const std::filesystem::path root = test_support::repo_root();
    REQUIRE_FALSE(root.empty());
    // 真实评估页只用于让净化页非空（不生成新图）；TAB-only 系统由 ScoreSystem 行结构给出。
    const auto image =
        common::decode_image(root / "assessment" / "P" / "parade" / "images" / "page_001.png");
    REQUIRE(image.ok());

    purification::PurifiedSet set;
    purification::PurifiedPage page;
    page.index = 0;
    page.image = image.value();
    for (int index = 0; index < 2; ++index) {
        purification::ScoreSystem system;
        system.index = index + 1;
        system.page = 0;
        const int top = 100 + index * 200;
        system.band = common::Rect{0, top, 400, 120};
        system.core = common::Rect{0, top + 10, 400, 100};
        system.deg = 13.0f;
        purification::RowLine tab;
        tab.kind = common::RowKind::kTab;
        tab.lines = {static_cast<float>(top + 20), static_cast<float>(top + 40),
                     static_cast<float>(top + 60), static_cast<float>(top + 80)};
        system.rows.push_back(std::move(tab));
        page.systems.push_back(std::move(system));
    }
    set.pages.push_back(std::move(page));

    skeleton::SkeletonOptions options; // systems_from_purify 默认 true
    const auto result = skeleton::build_skeleton(set, options);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kSkeletonFailed);
    CHECK(result.error().message.find("tab_only_unsupported") != std::string::npos);
    CHECK(result.error().message.find("page 1") != std::string::npos);
    CHECK(result.error().message.find("system 1") != std::string::npos);
}
