#include "catch_amalgamated.hpp"

#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../internal/rest_kind.hpp"
#include "../../staff/rest_internal.hpp"

namespace common = aiaomr::common;
namespace rest = aiaomr::measure::detail::rest;

namespace {

common::Image white_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    return image;
}

void paint_rect(common::Image& image, int x0, int y0, int x1, int y1) {
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            uint8_t* pixel = image.pixel(x, y);
            pixel[0] = 20;
            pixel[1] = 20;
            pixel[2] = 20;
        }
    }
}

} // namespace

TEST_CASE("rest components: 1px 谱线残留横条不并入整休止字形", "[measure][staff][rest][merge]") {
    // 合成小图只测形态：5 线 staff（线距 20）+ 被谱线行切成两段的整休止块 + 上方 1px 残留横条。
    // 旧实现把 1px 横条并进字形（bbox 15→17、fill 被摊薄），scale_140 的整休止因此失配；
    // 现在横条保持独立连通域，字形只合并上下两段。
    common::Image image = white_image(160, 120);
    paint_rect(image, 50, 34, 90, 48); // 整休止主体（跨谱线行 40，被擦成 34–38 / 42–48 两段）
    paint_rect(image, 50, 32, 90, 32); // 1px 高残留横条，纵向 gap=1px
    const std::vector<float> lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
    const std::vector<rest::Component> components =
        rest::find_components(image, lines, 20.0, aiaomr::measure::RestThresholds{});
    REQUIRE_FALSE(components.empty());

    const rest::Component* body = nullptr;
    int thin_bars = 0;
    for (const rest::Component& component : components) {
        if (component.box.x != 50) {
            continue;
        }
        if (component.box.height == 1) {
            ++thin_bars;
            CHECK(component.box.y == 32);
            continue;
        }
        if (body == nullptr || component.box.height > body->box.height) {
            body = &component;
        }
    }
    CHECK(thin_bars == 1);
    REQUIRE(body != nullptr);
    CHECK(body->box.y == 34);
    CHECK(body->box.height == 15);
}

TEST_CASE("rest kind_name: 导出名与 RestKind 一一对应", "[measure][staff][rest][kind]") {
    using aiaomr::measure::RestKind;
    CHECK(rest::kind_name(RestKind::kWhole) == "whole");
    CHECK(rest::kind_name(RestKind::kHalf) == "half");
    CHECK(rest::kind_name(RestKind::kQuarter) == "quarter");
    CHECK(rest::kind_name(RestKind::kEighth) == "8th");
    CHECK(rest::kind_name(RestKind::kSixteenth) == "16th");
    CHECK(rest::kind_name(RestKind::kThirtySecond) == "32nd");
    CHECK(rest::kind_name(RestKind::kSixtyFourth) == "64th");
    CHECK(rest::kind_name(RestKind::kUnknown) == "unknown");
}
