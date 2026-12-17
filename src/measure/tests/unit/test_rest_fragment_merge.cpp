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

TEST_CASE("rest components: 残条门随线距 deg 缩放（2px 残条在 deg=40 不并入、deg=20 仍合并）",
          "[measure][staff][rest][merge]") {
    // 0.05·deg：deg 20 时残条门 1px（2px 条按既有 gap 规则合并）；deg 40（1.4× 缩放）时门 2px，
    // 2px 残条不再并入扁平小字形（高度 ≤ deg），避免 1.4× 整休止 bbox 被拉高、fill 被摊薄。
    const auto components_for = [](double deg) {
        common::Image image = white_image(160, 300);
        paint_rect(image, 50, 62, 90, 63); // 2px 高残条（在首根谱线 60 的擦线行 59–61 之下）
        paint_rect(image, 50, 65, 90, 76); // 扁平字形（高度 12 <= deg，与残条隔 1 行）
        std::vector<float> lines;
        for (int index = 0; index < 5; ++index) {
            lines.push_back(static_cast<float>(60 + static_cast<int>(deg) * index));
        }
        return rest::find_components(image, lines, deg, aiaomr::measure::RestThresholds{});
    };

    const std::vector<rest::Component> native = components_for(20.0);
    int native_components = 0;
    for (const rest::Component& component : native) {
        if (component.box.x == 50) {
            ++native_components;
        }
    }
    CHECK(native_components == 1); // deg 20：残条门 1px，2px 条按既有 gap 合并

    const std::vector<rest::Component> scaled = components_for(40.0);
    int scaled_thin = 0;
    int scaled_flat = 0;
    for (const rest::Component& component : scaled) {
        if (component.box.x != 50) {
            continue;
        }
        if (component.box.height == 2) {
            ++scaled_thin;
            CHECK(component.box.y == 62);
        } else if (component.box.y == 65) {
            ++scaled_flat;
            CHECK(component.box.height == 12);
        }
    }
    CHECK(scaled_thin == 1);
    CHECK(scaled_flat == 1);
}

TEST_CASE("rest components: 残条与高块（> deg）仍可合并，既有符头/符干链不变",
          "[measure][staff][rest][merge]") {
    common::Image image = white_image(160, 300);
    paint_rect(image, 50, 45, 90, 46); // 2px 残条（deg 40 时是残条）
    paint_rect(image, 50, 50, 90, 97); // 高块 48 > deg=40（被 y=60 线行截断后仍并回）
    const std::vector<float> lines = {60.0f, 100.0f, 140.0f, 180.0f, 220.0f};
    const std::vector<rest::Component> components =
        rest::find_components(image, lines, 40.0, aiaomr::measure::RestThresholds{});
    REQUIRE_FALSE(components.empty());
    const rest::Component* merged = nullptr;
    for (const rest::Component& component : components) {
        if (component.box.x == 50) {
            merged = &component;
        }
    }
    REQUIRE(merged != nullptr);
    CHECK(merged->box.y == 45);
    CHECK(merged->box.height == 53);
}

TEST_CASE("rest components: deg=19.5 时 1px 谱线残条不并入整休止字形（残条门至少 1 行）",
          "[measure][staff][rest][merge]") {
    // P 归一化后 deg 可到 19.3–19.5，0.05·deg<1px；旧残条门与整数高度比较时，最小 1 行残条
    // 永远不算残条。合成 23x10 整休止 + 下方 9px 处 1px 残条（gap<=merge_gap_deg·deg=11.7px）：
    // 修复后残条门取 max(1 行, 0.05·deg)，1px 残条不并入、整休止保持 23x10。
    common::Image image = white_image(160, 200);
    paint_rect(image, 50, 62, 72, 71); // 整休止主体 23x10（y=62..71）
    paint_rect(image, 55, 82, 67, 82); // 1px 残留横条（y=82，距主体 9px）
    const std::vector<float> lines = {60.0f, 79.5f, 99.0f, 118.5f, 138.0f};
    const std::vector<rest::Component> components =
        rest::find_components(image, lines, 19.5, aiaomr::measure::RestThresholds{});

    const rest::Component* body = nullptr;
    int thin_bars = 0;
    for (const rest::Component& component : components) {
        if (component.box.x == 50) {
            body = &component;
        } else if (component.box.x == 55 && component.box.y == 82) {
            ++thin_bars;
            CHECK(component.box.height == 1);
        }
    }
    REQUIRE(body != nullptr);
    CHECK(body->box.y == 62);
    CHECK(body->box.height == 10);
    CHECK(body->box.width == 23);
    CHECK(thin_bars == 1);
}

TEST_CASE("rest components: deg=19.5 时 1px 残条仍并入高块（> deg），高块链不变",
          "[measure][staff][rest][merge]") {
    // 高块 27 行（>deg=19.5）会被线行擦断成 62–78 / 82–88 两段；两段互并成高块后，下方 1px
    // 残条（y=92）仍按既有 gap 规则并入高块（残条门只保护高度 ≤deg 的扁平字形）。
    common::Image image = white_image(160, 200);
    paint_rect(image, 50, 62, 72, 88); // 高块 23x27（跨 y=79.5 线行，被擦成两段）
    paint_rect(image, 55, 92, 67, 92); // 1px 残条（y=92）
    const std::vector<float> lines = {60.0f, 79.5f, 99.0f, 118.5f, 138.0f};
    const std::vector<rest::Component> components =
        rest::find_components(image, lines, 19.5, aiaomr::measure::RestThresholds{});

    const rest::Component* merged = nullptr;
    for (const rest::Component& component : components) {
        if (component.box.x == 50) {
            merged = &component;
        }
    }
    REQUIRE(merged != nullptr);
    CHECK(merged->box.y == 62);
    CHECK(merged->box.height == 31);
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
