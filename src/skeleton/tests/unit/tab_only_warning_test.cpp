// P0-15：整页 TAB-only 不静默失败：Error 消息带 tab_only_unsupported 根因。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../support.hpp"
#include "../../internal/image.hpp"

namespace common = aiaomr::common;
namespace purification = aiaomr::purify;
namespace skeleton = aiaomr::skeleton;
namespace test_support = aiaomr::skeleton::test_support;

TEST_CASE("skeleton TAB-only: 整页 TAB-only 失败消息带根因 warning", "[skeleton][tab-only]") {
    purification::PurifiedSet set;
    purification::PurifiedPage page;
    page.index = 0;
    page.image_width = 400;
    page.image_height = 600;
    common::Image image;
    image.width = 400;
    image.height = 600;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(image.width) * image.height * 3, 255);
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
        purification::PurifiedSystem item;
        item.system = page.systems.back();
        const int strip_top = index == 0 ? 0 : 220;
        const int strip_bottom = index == 0 ? 300 : 600;
        const common::Rect rect{0, strip_top, 400, strip_bottom - strip_top};
        item.frame.image = common::crop_region(image, rect);
        item.frame.page_rect = rect;
        item.frame.page_width = 400;
        item.frame.page_height = 600;
        item.frame.neighbor_top = index == 0 ? 0 : 220;
        item.frame.neighbor_bottom = index == 0 ? 300 : 600;
        set.systems.push_back(std::move(item));
    }
    set.pages.push_back(std::move(page));

    skeleton::SkeletonOptions options; // 系统只来自 purify systems
    const auto result = skeleton::build_skeleton(set, options);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kSkeletonFailed);
    CHECK(result.error().message.find("tab_only_unsupported") != std::string::npos);
    CHECK(result.error().message.find("page 1") != std::string::npos);
    CHECK(result.error().message.find("system 1") != std::string::npos);
}
