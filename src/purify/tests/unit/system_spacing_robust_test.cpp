#include "catch_amalgamated.hpp"

#include <algorithm>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../system/detect.hpp"
#include "../../system/detect/internal.hpp"
#include "aiaomr/common/api.hpp"

namespace {

using aiaomr::purify::detail::BlockKind;
using aiaomr::purify::detail::build_typed_blocks;
using aiaomr::purify::detail::detect_system_bands_by_spacing;
using aiaomr::purify::detail::estimate_line_spacing;
using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::SystemDetectParams;
using aiaomr::purify::detail::TypedBlock;

GrayImage blank_page(int width, int height) {
    GrayImage gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 255);
    return gray;
}

void paint_row(GrayImage& gray, int y) {
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = 0; x < gray.width; ++x) {
        gray.pixels[gray.index(x, y)] = 0;
    }
}

const TypedBlock* find_block(const std::vector<TypedBlock>& blocks, BlockKind kind) {
    for (const TypedBlock& block : blocks) {
        if (block.kind == kind) {
            return &block;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("line spacing: ±1px 行心抖动不再把 staff 线距拆散到全 gap 中位",
          "[purify][system][spacing]") {
    // staff 线距在 23/24 间抖动（单块内无任一值出现 3 次）；TAB 弦距 35/36/37 同样抖动。
    // 旧实现找不到计数 ≥3 的 base，回退到全部 gap 的中位（35），把 TAB 判成 staff。
    const std::vector<int> centers = {0, 24, 47, 71, 94, 174, 209, 245, 282, 318};
    const SystemDetectParams params;
    const int spacing = estimate_line_spacing(centers, params);
    CHECK(spacing >= 23);
    CHECK(spacing <= 24);

    const std::vector<TypedBlock> blocks = build_typed_blocks(centers, spacing, params);
    const TypedBlock* staff = find_block(blocks, BlockKind::kStaff);
    const TypedBlock* tab = find_block(blocks, BlockKind::kTab);
    REQUIRE(staff != nullptr);
    REQUIRE(tab != nullptr);
    CHECK(staff->lines() == 5);
    CHECK(tab->lines() == 5);
}

TEST_CASE("line spacing: 1.4x 缩放下 2px 线心抖动按相对容差并组（staff 不落入全 gap 中位）",
          "[purify][system][spacing]") {
    // 1.4x 缩放后 staff 线距 ~32 在 31/33 间抖（差 2px），TAB 弦距 ~49 在 48/49/50 间抖；
    // 旧 ±1px 并组把 31/33 分成两组（各 2 次 < 3），回退全 gap 中位 40 → TAB 被误判。
    // 新规则 ceil(5%×gap)：31→容差 2，31/33 同组；staff 与 TAB 差 ≥45% 不并组。
    const std::vector<int> centers = {0, 31, 64, 95, 128, 218, 266, 316, 365};
    const SystemDetectParams params;
    const int spacing = estimate_line_spacing(centers, params);
    CHECK(spacing >= 31);
    CHECK(spacing <= 33);

    const std::vector<TypedBlock> blocks = build_typed_blocks(centers, spacing, params);
    const TypedBlock* staff = find_block(blocks, BlockKind::kStaff);
    const TypedBlock* tab = find_block(blocks, BlockKind::kTab);
    REQUIRE(staff != nullptr);
    REQUIRE(tab != nullptr);
    CHECK(staff->lines() == 5);
    CHECK(tab->lines() == 4);
}

TEST_CASE("staff block: 端点 2 倍线距的杂线不并入 5 线 staff", "[purify][system][spacing]") {
    // 5 线 staff（线距 17）+ 4 线 TAB（弦距 26）+ staff 上方 2.06× 线距处一条杂线（梁边/UI 边）。
    // 旧实现按 block_gap=2.2s 把杂线并成 6 线 staff，hanabi contrast 的 staff 行因此错位。
    GrayImage page = blank_page(400, 320);
    for (const int y : {25, 60, 77, 94, 111, 128, 190, 216, 242, 268}) {
        paint_row(page, y);
    }
    const std::vector<aiaomr::purify::detail::SystemBand> bands =
        detect_system_bands_by_spacing(page, SystemDetectParams{});
    REQUIRE(bands.size() == 1);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].first_line_centers == std::vector<int>{60, 77, 94, 111, 128});
    CHECK(bands[0].tab_lines == 4);
    CHECK(bands[0].second_line_centers == std::vector<int>{190, 216, 242, 268});
}

TEST_CASE("staff block: 4 线块线距明显大于页内 5 线 staff 线距时判 TAB",
          "[purify][system][spacing]") {
    // 全局 s 被杂线拉偏成 29 时，35px 弦距的 4 线 TAB 会落进 staff 容差（35/29≈1.21）。
    // 页内已有 5 线 staff（线距 23.5）时，应按它把 4 线块判回 TAB。
    const std::vector<int> centers = {0, 24, 47, 71, 94, 300, 335, 371, 406};
    const std::vector<TypedBlock> blocks = build_typed_blocks(centers, 29, SystemDetectParams{});
    const TypedBlock* staff = find_block(blocks, BlockKind::kStaff);
    const TypedBlock* tab = find_block(blocks, BlockKind::kTab);
    REQUIRE(staff != nullptr);
    REQUIRE(tab != nullptr);
    CHECK(staff->lines() == 5);
    CHECK(tab->lines() == 4);
}
