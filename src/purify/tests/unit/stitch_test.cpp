#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "../synthetic.hpp"
#include "../../internal/image_ops.hpp"
#include "../../internal/page_ops.hpp"
#include "../../stitch/order.hpp"
#include "../../stitch/overlap.hpp"
#include "../../stitch/system.hpp"

using aiaomr::purify::detail::frame_similarity;
using aiaomr::purify::detail::match_vertical;
using aiaomr::purify::detail::order_and_dedupe;
using aiaomr::purify::detail::stitch_sequence;
using aiaomr::purify::detail::stitch_systems;
using aiaomr::purify::detail::to_gray;
using namespace aiaomr::purify::test;
namespace common = aiaomr::common;

namespace {

aiaomr::purify::PurifyOptions default_options() {
    aiaomr::purify::PurifyOptions options;
    options.min_overlap = 0.05;
    options.max_side_px = 4096;
    return options;
}

// 合成 V 帧的系统布局：横向长线（五线 + TAB 弦）+ 竖小节线 + 唯一墨块。
// 两套 style 的横向线在 x 上几乎不重叠，确保不同系统的 NCC 低；同一系统跨帧
// 必须用同一 style，这样重叠带才能匹配上。
struct SystemStyle {
    int line_x0;
    int line_x1;
    int bar_offset;
    int marker_x;
};

constexpr int kStaffLines = 5;
constexpr int kStaffSpacing = 12;
constexpr int kTabSpacing = 18;
constexpr int kFrameWidth = 640;
constexpr int kFrameHeight = 900;

void draw_system(common::Image& image, int staff_top, int tab_top, int tab_strings,
                 const SystemStyle& style) {
    const int line_width = style.line_x1 - style.line_x0;
    for (int line = 0; line < kStaffLines; ++line) {
        fill_rect(image,
                  common::Rect{style.line_x0, staff_top + line * kStaffSpacing, line_width, 2},
                  30, 30, 30);
    }
    for (int string = 0; string < tab_strings; ++string) {
        fill_rect(image,
                  common::Rect{style.line_x0, tab_top + string * kTabSpacing, line_width, 2},
                  30, 30, 30);
    }
    const int bar_bottom = tab_top + (tab_strings - 1) * kTabSpacing;
    for (int bar = 0; bar < 4; ++bar) {
        const int x = style.line_x0 + 20 + style.bar_offset + bar * 60;
        fill_rect(image, common::Rect{x, staff_top, 2, bar_bottom - staff_top + 2}, 40, 40, 40);
    }
    fill_rect(image, common::Rect{style.marker_x, staff_top + 6, 14, 14}, 20, 20, 20);
}

// 上一帧系统 2 的 TAB 带被帧底裁掉，只剩 2 根弦；下一帧顶部有同一系统的完整
// 4 弦版本。旧实现总保留上一帧（残缺）版本，新实现应选完整版本。
common::Image make_overlap_frame(bool upper) {
    const SystemStyle style_a{20, 300, 0, 120};
    const SystemStyle style_b{340, 620, 37, 440};
    common::Image image = make_rgb(kFrameWidth, kFrameHeight);
    if (upper) {
        draw_system(image, 100, 218, 4, style_a);
        draw_system(image, 500, 618, 2, style_b);
    } else {
        draw_system(image, 100, 218, 4, style_b);
        draw_system(image, 500, 618, 4, style_a);
    }
    return image;
}

// 整页长横线（暗像素 >= 35% 宽）的行聚成“线”后的条数：5 根五线 + 4 根 TAB 弦 = 9。
std::size_t count_long_lines(const common::Image& image) {
    const auto gray = to_gray(image);
    const int min_pixels = std::max(8, static_cast<int>(std::lround(gray.width * 0.35)));
    std::size_t lines = 0;
    int previous = -1000;
    for (int y = 0; y < gray.height; ++y) {
        int dark = 0;
        for (int x = 0; x < gray.width; ++x) {
            if (gray.at(x, y) < 170) {
                ++dark;
            }
        }
        if (dark < min_pixels) {
            continue;
        }
        if (y - previous > 3) {
            ++lines;
        }
        previous = y;
    }
    return lines;
}

}  // namespace

TEST_CASE("stitch: 重叠估计与真实重叠一致", "[purify][stitch]") {
    const auto page = make_tall_page();
    const auto upper = crop_copy(page, common::Rect{0, 0, 300, 260});
    const auto lower = crop_copy(page, common::Rect{0, 180, 300, 220});
    const auto gray_upper = aiaomr::purify::detail::to_gray(upper);
    const auto gray_lower = aiaomr::purify::detail::to_gray(lower);
    const auto match = match_vertical(gray_upper, gray_lower, 0.05, 0.95, true);
    CHECK(std::abs(match.rows - 80) <= 4);
    CHECK(match.score > 0.8);
}

TEST_CASE("stitch: 帧序按重叠重排（上下颠倒的输入）", "[purify][stitch]") {
    const auto page = make_tall_page();
    std::vector<common::Image> frames;
    frames.push_back(crop_copy(page, common::Rect{0, 180, 300, 220}));   // 下帧
    frames.push_back(crop_copy(page, common::Rect{0, 0, 300, 260}));     // 上帧
    const auto ordered = order_and_dedupe(frames, default_options(), true);
    REQUIRE(ordered.order.size() == 2);
    CHECK(ordered.order[0] == 1);
    CHECK(ordered.order[1] == 0);
    CHECK_FALSE(ordered.ambiguous);
}

TEST_CASE("stitch: 两帧拼成一页，接缝落在空白行不切墨迹", "[purify][stitch]") {
    const auto page = make_tall_page();
    std::vector<common::Image> frames;
    frames.push_back(crop_copy(page, common::Rect{0, 0, 300, 260}));
    frames.push_back(crop_copy(page, common::Rect{0, 180, 300, 220}));
    const std::vector<int> order{0, 1};
    const auto stitched = stitch_sequence(frames, {}, order, default_options());
    REQUIRE(stitched.pages.size() == 1);
    CHECK(stitched.warnings.empty());
    const auto& merged = stitched.pages.front();
    CHECK(merged.image.height == 400);
    REQUIRE(merged.seams.size() == 1);
    // 接缝应落在重叠带内，且选中行没有墨迹。
    CHECK(merged.seams.front() >= 184);
    CHECK(merged.seams.front() <= 256);
    CHECK(merged.sources.size() == 2);
    // 接缝行没有横线/音符块，只允许少量竖线墨迹。
    const std::size_t seam_dark =
        count_dark_pixels(merged.image, common::Rect{0, merged.seams.front(), 300, 1});
    std::size_t max_row_dark = 0;
    for (int y = 0; y < merged.image.height; ++y) {
        max_row_dark = std::max(
            max_row_dark, count_dark_pixels(merged.image, common::Rect{0, y, 300, 1}));
    }
    CHECK(max_row_dark > 150);
    CHECK(seam_dark <= 20);
}

TEST_CASE("stitch: 重复帧被去重", "[purify][stitch]") {
    const auto page = make_tall_page();
    const auto frame = crop_copy(page, common::Rect{0, 0, 300, 260});
    std::vector<common::Image> frames{frame, frame};
    const auto ordered = order_and_dedupe(frames, default_options(), true);
    CHECK(ordered.dropped_frames == 1);
    REQUIRE(ordered.order.size() == 1);
    CHECK(ordered.order.front() == 0);
    const auto a = aiaomr::purify::detail::to_gray(frame);
    CHECK(frame_similarity(a, a) == Catch::Approx(1.0));
}

TEST_CASE("stitch: 重叠不足输出多页并记 low_overlap", "[purify][stitch]") {
    const auto page = make_tall_page(300, 700);
    std::vector<common::Image> frames;
    frames.push_back(crop_copy(page, common::Rect{0, 0, 300, 150}));
    frames.push_back(crop_copy(page, common::Rect{0, 550, 300, 150}));
    const auto gray_a = aiaomr::purify::detail::to_gray(frames[0]);
    const auto gray_b = aiaomr::purify::detail::to_gray(frames[1]);
    const auto probe = match_vertical(gray_a, gray_b, 0.05, 0.40, true);
    INFO("unrelated frames score=" << probe.score << " rows=" << probe.rows);
    CHECK(probe.score < 0.75);
    const std::vector<int> order{0, 1};
    const auto stitched = stitch_sequence(frames, {}, order, default_options());
    CHECK(stitched.pages.size() == 2);
    bool has_low_overlap = false;
    for (const auto& warning : stitched.warnings) {
        has_low_overlap = has_low_overlap || warning.code == "low_overlap";
    }
    CHECK(has_low_overlap);
}

TEST_CASE("stitch: 重叠系统带优先完整帧（帧底残缺 TAB 被下一帧完整版替换）",
          "[purify][stitch][system]") {
    // upper：系统 1 完整 + 系统 2 只有 2 根 TAB 弦（被帧底裁掉）。
    // lower：系统 1 = upper 系统 2 的完整 4 弦版本，系统 2 是新系统。
    std::vector<common::Image> frames{make_overlap_frame(true), make_overlap_frame(false)};
    auto options = default_options();
    options.system_stitch = true;
    const auto stitched = stitch_systems(
        std::span<const common::Image>(frames.data(), frames.size()), {}, options);
    REQUIRE(stitched.pages.size() == 1);
    const auto& page = stitched.pages.front();
    REQUIRE(page.image.width == kFrameWidth);
    // 保留残缺版本：9 + 7 + 9 = 25 根长线；选完整版本：9 + 9 + 9 = 27 根。
    const std::size_t lines = count_long_lines(page.image);
    INFO("stitched page long lines=" << lines
                                     << " (upper partial kept would be 25, complete=27)");
    CHECK(lines == 27);
}
