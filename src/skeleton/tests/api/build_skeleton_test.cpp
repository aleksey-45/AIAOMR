#include "catch_amalgamated.hpp"

#include <string>
#include <vector>

#include "../synthetic_page.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;

TEST_CASE("skeleton api: 合成页给出系统/小节裁片", "[skeleton][api]") {
    const auto set = aiaomr::skeleton::test::make_two_system_page();
    const auto result = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    REQUIRE(result.ok());
    const auto& value = result.value();
    CHECK(value.meta.systems.size() == 2);
    CHECK(value.meta.string_count == 4);
    CHECK(value.measures.size() == 6);
    int index = 0;
    for (const auto& measure : value.measures) {
        ++index;
        CHECK(measure.index == index);
        CHECK(measure.page == 0);
        CHECK(measure.printed == 0);
        CHECK(measure.multi_rest_count == 1);
        CHECK(!measure.image.empty());
        CHECK(measure.box.width > 0);
        CHECK(measure.box.height > 0);
        CHECK(measure.box.x >= 0);
        CHECK(measure.box.y >= 0);
        CHECK(measure.box.x1() <= set.pages.front().image.width);
        CHECK(measure.box.y1() <= set.pages.front().image.height);
        CHECK(measure.staff_lines.size() == 5);
        CHECK(measure.tab_lines.size() == 4);
        // 线位是相对裁片的 y，必须落在裁片内。
        for (const float y : measure.staff_lines) {
            CHECK(y >= 0.0f);
            CHECK(y <= static_cast<float>(measure.image.height));
        }
    }
    // 每系统 3 格；系统内从左到右，跨系统不要求 x 单调。
    for (const int system : {1, 2}) {
        int count = 0;
        float last_x1 = -1.0f;
        for (const auto& measure : value.measures) {
            if (measure.system != system) {
                continue;
            }
            ++count;
            CHECK(static_cast<float>(measure.box.x1()) > last_x1);
            last_x1 = static_cast<float>(measure.box.x1());
        }
        CHECK(count == 3);
    }
}

TEST_CASE("skeleton api: 空输入返回 E_SKELETON_FAILED", "[skeleton][api]") {
    aiaomr::purify::PurifiedSet empty;
    const auto result = skeleton::build_skeleton(empty, skeleton::SkeletonOptions{});
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kSkeletonFailed);
}

TEST_CASE("skeleton api: dump/JSON 同输入两次一致", "[skeleton][api]") {
    const auto set = aiaomr::skeleton::test::make_two_system_page();
    const auto first = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    const auto second = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    REQUIRE(first.ok());
    REQUIRE(second.ok());
    const std::string first_json = common::write_json_string(skeleton::to_json(first.value()));
    const std::string second_json = common::write_json_string(skeleton::to_json(second.value()));
    CHECK(first_json == second_json);
    CHECK(first.value().measures.size() == second.value().measures.size());
}

TEST_CASE("skeleton api: 蓝色/绿色 JSON 字段齐全", "[skeleton][api]") {
    const auto set = aiaomr::skeleton::test::make_two_system_page();
    const auto result = skeleton::build_skeleton(set, skeleton::SkeletonOptions{});
    REQUIRE(result.ok());
    const common::Json json = skeleton::to_json(result.value());
    CHECK(json["schema_version"] == 1);
    CHECK(json.contains("meta"));
    CHECK(json["meta"].contains("clef"));
    CHECK(json["meta"].contains("barlines"));
    CHECK(json["meta"].contains("multi_rests"));
    CHECK(json.contains("systems"));
    CHECK(json.contains("measures"));
    CHECK(json.contains("warnings"));
}
