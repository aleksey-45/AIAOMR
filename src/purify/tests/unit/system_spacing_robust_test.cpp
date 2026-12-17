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

void paint_row_segment(GrayImage& gray, int y, int x0, int x1) {
    if (y < 0 || y >= gray.height) {
        return;
    }
    for (int x = std::max(0, x0); x < std::min(gray.width, x1); ++x) {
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

TEST_CASE("line spacing: 单条 5 线 staff 的 gap 2+2 抖动不被单条 TAB 的 3 个同距 gap 抢走 base",
          "[purify][system][spacing]") {
    // 页尾短系统谱线不足 60% 页宽、不参与主 pass；主 pass 只剩一条 full-width 5 线 staff
    // （gap 20/19/19/20，每个值只出现 2 次）和紧随的 4 线 TAB（29/29/29，恰好 3 次）。
    // 旧实现按“精确计数 ≥3”选 base 会取 29（TAB 弦距）→ staff 块 19.5/29 判 Other 被丢；
    // 相对容差并组把 19/20 合为 4 次，base 应落在 19。
    const std::vector<int> centers = {49, 69, 88, 107, 127, 205, 234, 263, 292};
    const SystemDetectParams params;
    const int spacing = estimate_line_spacing(centers, params);
    CHECK(spacing >= 19);
    CHECK(spacing <= 20);

    const std::vector<TypedBlock> blocks = build_typed_blocks(centers, spacing, params);
    const TypedBlock* staff = find_block(blocks, BlockKind::kStaff);
    const TypedBlock* tab = find_block(blocks, BlockKind::kTab);
    REQUIRE(staff != nullptr);
    REQUIRE(tab != nullptr);
    CHECK(staff->lines() == 5);
    CHECK(tab->lines() == 4);
}

TEST_CASE(
    "system bands: 单条 full-width staff 的 2+2 gap 抖动页仍与 TAB 成带（末条短系统另由残区补回）",
    "[purify][system][spacing]") {
    // 合成页复现“主 pass 只有一条 full-width 5 线 staff + 4 线 TAB；页尾短系统只有 ~38% 页宽”
    // 的几何：staff gap 20/19/19/20（2+2），TAB 29/29/29（各 3 次）。旧实现把上系统判成
    // TAB-only（staff_lines=0）；修复后两条都应为 staff+TAB。
    GrayImage page = blank_page(400, 1000);
    for (const int y : {49, 69, 88, 107, 127, 205, 234, 263, 292}) {
        paint_row(page, y);
    }
    for (const int y : {435, 455, 474, 494, 513, 591, 620, 649, 678}) {
        paint_row_segment(page, y, 0, 150);
    }
    const std::vector<aiaomr::purify::detail::SystemBand> bands =
        detect_system_bands_by_spacing(page, SystemDetectParams{});
    REQUIRE(bands.size() == 2);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].tab_lines == 4);
    CHECK(bands[0].first_line_centers == std::vector<int>{49, 69, 88, 107, 127});
    CHECK(bands[0].second_line_centers == std::vector<int>{205, 234, 263, 292});
    CHECK(bands[1].staff_lines == 5);
    CHECK(bands[1].tab_lines == 4);
    CHECK(bands[1].first_line_centers == std::vector<int>{435, 455, 474, 494, 513});
    CHECK(bands[1].second_line_centers == std::vector<int>{591, 620, 649, 678});
}

TEST_CASE("staff block: 7 线块内部离群 gap 拆出 2 条噪声线 → 保留近等距 5 线",
          "[purify][system][spacing]") {
    // σ15@1.40 page1 sys4 形态：噪声顶带把 2 条假线 [5,15] 并进真 5 线 [61,85,108,133,156]；
    // 端点规则只看首/尾相邻 gap（10/23 ≤1.6×23.5）漏掉内部 gap 46。新规则按最大 gap 拆开，
    // 右侧恰为近等距 5 线 → 丢左侧 2 条；TAB 带 4 线不受影响。
    const std::vector<int> centers = {5, 15, 61, 85, 108, 133, 156, 265, 300, 336, 372};
    const std::vector<TypedBlock> blocks = build_typed_blocks(centers, 23, SystemDetectParams{});
    const TypedBlock* staff = find_block(blocks, BlockKind::kStaff);
    const TypedBlock* tab = find_block(blocks, BlockKind::kTab);
    REQUIRE(staff != nullptr);
    REQUIRE(tab != nullptr);
    CHECK(staff->lines() == 5);
    CHECK(staff->centers == std::vector<int>{61, 85, 108, 133, 156});
    CHECK(tab->lines() == 4);
    CHECK(tab->centers == std::vector<int>{265, 300, 336, 372});
}

TEST_CASE("staff block: 内部离群 gap 在尾部（2 条噪声线在下）同样只保留近等距 5 线",
          "[purify][system][spacing]") {
    const std::vector<int> centers = {61, 85, 108, 133, 156, 202, 212, 320, 356, 392, 428};
    const std::vector<TypedBlock> blocks = build_typed_blocks(centers, 23, SystemDetectParams{});
    const TypedBlock* staff = find_block(blocks, BlockKind::kStaff);
    REQUIRE(staff != nullptr);
    CHECK(staff->lines() == 5);
    CHECK(staff->centers == std::vector<int>{61, 85, 108, 133, 156});
}

TEST_CASE("staff block: 线距近均匀的真 6/7 线多谱表块不被误裁", "[purify][system][spacing]") {
    SECTION("6 线等距 staff 块保持 6 行") {
        const std::vector<int> centers = {0, 24, 48, 72, 96, 120};
        const std::vector<TypedBlock> blocks =
            build_typed_blocks(centers, 24, SystemDetectParams{});
        REQUIRE(blocks.size() == 1);
        CHECK(blocks[0].kind == BlockKind::kStaff);
        CHECK(blocks[0].lines() == 6);
        CHECK(blocks[0].centers == centers);
    }
    SECTION("7 线等距 staff 块保持 7 行") {
        const std::vector<int> centers = {0, 24, 48, 72, 96, 120, 144};
        const std::vector<TypedBlock> blocks =
            build_typed_blocks(centers, 24, SystemDetectParams{});
        REQUIRE(blocks.size() == 1);
        CHECK(blocks[0].kind == BlockKind::kStaff);
        CHECK(blocks[0].lines() == 7);
        CHECK(blocks[0].centers == centers);
    }
    SECTION("6 线块内部 gap=2s 但两侧都不是 5 行：保守不裁") {
        const std::vector<int> centers = {0, 30, 60, 120, 150, 180};
        const std::vector<TypedBlock> blocks =
            build_typed_blocks(centers, 30, SystemDetectParams{});
        REQUIRE(blocks.size() == 1);
        CHECK(blocks[0].kind == BlockKind::kStaff);
        CHECK(blocks[0].lines() == 6);
        CHECK(blocks[0].centers == centers);
    }
}

TEST_CASE("system bands: σ15@1.40 形态的 7 行 staff 合成页产出 5 行 staff + 4 线 TAB",
          "[purify][system][spacing]") {
    // 合成页复现：顶带 [5,15] 假线被线行检测并入真 staff [61,85,108,133,156]（gap 46>1.6×23.5）。
    // 修复前 bands[0].staff_lines==7 → measure rest 因 staff_lines!=5 abstain；修复后为 5 行且
    // 行线中心正好是真 5 线（band 的 first_line 也从 5 回到 61）。
    GrayImage page = blank_page(400, 500);
    for (const int y : {5, 15, 61, 85, 108, 133, 156, 265, 300, 336, 372}) {
        paint_row(page, y);
    }
    const std::vector<aiaomr::purify::detail::SystemBand> bands =
        detect_system_bands_by_spacing(page, SystemDetectParams{});
    REQUIRE(bands.size() == 1);
    CHECK(bands[0].staff_lines == 5);
    CHECK(bands[0].first_line == 61);
    CHECK(bands[0].first_line_centers == std::vector<int>{61, 85, 108, 133, 156});
    CHECK(bands[0].tab_lines == 4);
    CHECK(bands[0].second_line_centers == std::vector<int>{265, 300, 336, 372});
}
