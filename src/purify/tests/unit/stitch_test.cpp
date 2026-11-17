#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "../synthetic.hpp"
#include "../../internal/image_ops.hpp"
#include "../../internal/page_ops.hpp"
#include "../../stitch/order.hpp"
#include "../../stitch/overlap.hpp"

using aiaomr::purify::detail::frame_similarity;
using aiaomr::purify::detail::match_vertical;
using aiaomr::purify::detail::order_and_dedupe;
using aiaomr::purify::detail::stitch_sequence;
using namespace aiaomr::purify::test;
namespace common = aiaomr::common;

namespace {

aiaomr::purify::PurifyOptions default_options() {
    aiaomr::purify::PurifyOptions options;
    options.min_overlap = 0.05;
    options.max_side_px = 4096;
    return options;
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
