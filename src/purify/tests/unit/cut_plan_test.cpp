#include "catch_amalgamated.hpp"

#include <cstddef>
#include <vector>

#include "../../stitch/cut_plan.hpp"

namespace {

using aiaomr::purify::detail::BandSpan;
using aiaomr::purify::detail::CutPage;
using aiaomr::purify::detail::CutPolicy;
using aiaomr::purify::detail::plan_pages;

BandSpan band(std::size_t frame, int height) {
    BandSpan span;
    span.source_frame = frame;
    span.y0 = 0;
    span.y1 = height;
    span.height = height;
    return span;
}

std::vector<BandSpan> bands_of(const std::vector<std::pair<std::size_t, int>>& spec) {
    std::vector<BandSpan> bands;
    bands.reserve(spec.size());
    for (const auto& [frame, height] : spec) {
        bands.push_back(band(frame, height));
    }
    return bands;
}

CutPolicy policy_for(bool preserve, bool legacy, int max_height, int gap = 10) {
    CutPolicy policy;
    policy.ordered_pages = true;
    policy.preserve_input_pages = preserve;
    policy.legacy_pack_by_height = legacy;
    policy.max_page_height = max_height;
    policy.band_gap_px = gap;
    return policy;
}

// 统一不变量：连续覆盖、不丢/不重复、页序=输入序、页高=Σh+gap 且 ≤max；
// preserve 模式每页 source_frames 唯一。
void check_invariants(const std::vector<BandSpan>& bands, const CutPolicy& policy,
                      const std::vector<CutPage>& pages) {
    REQUIRE_FALSE(pages.empty());
    std::size_t expected_first = 0;
    for (const CutPage& page : pages) {
        CHECK(page.first_band == expected_first);
        REQUIRE(page.last_band >= page.first_band);
        REQUIRE(page.last_band < bands.size());
        long long height = 0;
        std::vector<std::size_t> frames;
        for (std::size_t index = page.first_band; index <= page.last_band; ++index) {
            height += bands[index].height;
            if (frames.empty() || frames.back() != bands[index].source_frame) {
                frames.push_back(bands[index].source_frame);
            }
        }
        height += static_cast<long long>(policy.band_gap_px) *
                  static_cast<long long>(page.last_band - page.first_band);
        CHECK(static_cast<long long>(page.height) == height);
        CHECK(page.height <= policy.max_page_height);
        CHECK(page.source_frames == frames);
        if (policy.preserve_input_pages && !policy.legacy_pack_by_height) {
            CHECK(page.source_frames.size() == 1);   // 一输入图一页
        }
        expected_first = page.last_band + 1;
    }
    CHECK(expected_first == bands.size());   // 连续覆盖，不丢/不重复
}

}  // namespace

TEST_CASE("cut plan: ordered+preserve 每输入图一页，帧内超高在 band 边界切",
          "[purify][stitch][cut-plan]") {
    const auto bands = bands_of({{0, 100}, {0, 100}, {1, 100}, {1, 100}});
    const CutPolicy policy = policy_for(/*preserve=*/true, /*legacy=*/false, 1000);
    const std::vector<CutPage> pages = plan_pages(bands, policy);
    check_invariants(bands, policy, pages);
    REQUIRE(pages.size() == 2);                 // frame 0 / frame 1
    CHECK(pages[0].source_frames == std::vector<std::size_t>{0});
    CHECK(pages[1].source_frames == std::vector<std::size_t>{1});
    CHECK(pages[0].height == 210);              // 100+10+100
    // 帧变化即使总高没超 max 也切页，不允许跨页 carry。
    CHECK(pages[0].last_band + 1 == pages[1].first_band);
}

TEST_CASE("cut plan: 单帧超高按 band 边界切页，页高≤max",
          "[purify][stitch][cut-plan]") {
    const auto bands = bands_of({{0, 300}, {0, 300}, {0, 300}});
    const CutPolicy policy = policy_for(/*preserve=*/true, /*legacy=*/false, 500);
    const std::vector<CutPage> pages = plan_pages(bands, policy);
    check_invariants(bands, policy, pages);
    REQUIRE(pages.size() == 3);                 // 300+10+300 > 500 → 每页一条 band
    for (const CutPage& page : pages) {
        CHECK(page.source_frames == std::vector<std::size_t>{0});
    }
}

TEST_CASE("cut plan: legacy 按高度打包可跨帧（回滚语义）",
          "[purify][stitch][cut-plan]") {
    const auto bands = bands_of({{0, 100}, {0, 100}, {1, 100}, {1, 100}});
    const CutPolicy policy = policy_for(/*preserve=*/false, /*legacy=*/true, 350);
    const std::vector<CutPage> pages = plan_pages(bands, policy);
    check_invariants(bands, policy, pages);
    REQUIRE(pages.size() == 2);                 // 每页 2 条（210≤300），跨帧允许
    CHECK(pages[0].source_frames == (std::vector<std::size_t>{0, 1}));   // 跨帧打包
    CHECK(pages[1].source_frames == (std::vector<std::size_t>{1}));
}

TEST_CASE("cut plan: 重复 frame 非连续输入按输入序逐段成页",
          "[purify][stitch][cut-plan]") {
    const auto bands = bands_of({{0, 80}, {1, 80}, {0, 80}});
    const CutPolicy policy = policy_for(/*preserve=*/true, /*legacy=*/false, 1000);
    const std::vector<CutPage> pages = plan_pages(bands, policy);
    check_invariants(bands, policy, pages);
    REQUIRE(pages.size() == 3);                 // 页序=输入序，不重排
    CHECK(pages[0].source_frames == std::vector<std::size_t>{0});
    CHECK(pages[1].source_frames == std::vector<std::size_t>{1});
    CHECK(pages[2].source_frames == std::vector<std::size_t>{0});
}

TEST_CASE("cut plan: 空输入返回空页", "[purify][stitch][cut-plan]") {
    const std::vector<BandSpan> bands;
    CHECK(plan_pages(bands, policy_for(true, false, 1000)).empty());
}

TEST_CASE("cut plan: invalid 输入（单 band 超高/非正高/max 非正）返回空",
          "[purify][stitch][cut-plan]") {
    const auto too_tall = bands_of({{0, 600}});
    CHECK(plan_pages(too_tall, policy_for(true, false, 500)).empty());

    std::vector<BandSpan> bad = bands_of({{0, 100}, {0, 0}});
    CHECK(plan_pages(bad, policy_for(true, false, 500)).empty());

    const auto bands = bands_of({{0, 100}});
    CutPolicy bad_policy = policy_for(true, false, 0);
    CHECK(plan_pages(bands, bad_policy).empty());
    bad_policy = policy_for(true, false, 500, /*gap=*/-1);
    CHECK(plan_pages(bands, bad_policy).empty());
}

TEST_CASE("cut plan: preserve 页序单调（同帧页连续、单帧多页不穿插）",
          "[purify][stitch][cut-plan]") {
    const auto bands = bands_of({{0, 300}, {0, 300}, {1, 100}, {2, 100}});
    CutPolicy policy = policy_for(/*preserve=*/true, /*legacy=*/false, 500);
    const std::vector<CutPage> pages = plan_pages(bands, policy);
    check_invariants(bands, policy, pages);
    int previous_frame = -1;
    for (const CutPage& page : pages) {
        REQUIRE(page.source_frames.size() == 1);
        const int frame = static_cast<int>(page.source_frames.front());
        CHECK(frame >= previous_frame);   // 帧分组单调：同帧多页连续，不被后续帧穿插
        previous_frame = frame;
    }
}
