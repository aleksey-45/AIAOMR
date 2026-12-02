#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "aiaomr/purify/api.hpp"

#include "../../internal/image_ops.hpp"
#include "../../stitch/overlap.hpp"
#include "../../stitch/system/internal.hpp"
#include "../../stitch/system_internal.hpp"

namespace {

using aiaomr::purify::PurifyOptions;
using aiaomr::purify::detail::BandRef;
using aiaomr::purify::detail::dedupe_band_sequence;
using aiaomr::purify::detail::FrameBands;
using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::OrderedStitchContext;
using aiaomr::purify::detail::overlap_band_count;
using aiaomr::purify::detail::SystemBand;

void paint_block(GrayImage* image, int x, int y, int width, int height, uint8_t value) {
    for (int row = std::max(0, y); row < std::min(image->height, y + height); ++row) {
        for (int col = std::max(0, x); col < std::min(image->width, x + width); ++col) {
            image->pixels[image->index(col, row)] = value;
        }
    }
}

// 造一条系统带的匹配缩略图：五线 + TAB 四线（线行占宽 60%，NCC 里由线主导）+ 线外墨迹块。
// variant 决定墨迹位置，让“内容不同”的带在线行几乎相同的情况下只差音符/数字。
GrayImage make_band_sample(int variant) {
    GrayImage sample;
    sample.width = 160;
    sample.height = 200;
    sample.pixels.assign(static_cast<std::size_t>(sample.width) *
                             static_cast<std::size_t>(sample.height),
                         255);
    const int staff_rows[] = {30, 44, 58, 72, 86};
    for (const int row : staff_rows) {
        paint_block(&sample, 20, row, 120, 1, 0);
    }
    const int tab_rows[] = {136, 152, 168, 184};
    for (const int row : tab_rows) {
        paint_block(&sample, 20, row, 120, 1, 0);
    }
    for (int note = 0; note < 6; ++note) {
        const int x = 20 + (note * 37 + variant * 71) % 100;
        const int y = 18 + (note * 13 + variant * 29) % 62;
        paint_block(&sample, x, y, 12, 8, 0);
    }
    for (int digit = 0; digit < 6; ++digit) {
        const int x = 20 + (digit * 29 + variant * 53) % 100;
        const int y = 126 + (digit * 11 + variant * 17) % 54;
        paint_block(&sample, x, y, 8, 12, 0);
    }
    return sample;
}

SystemBand make_band(int top, int tab_lines) {
    SystemBand band;
    band.y0 = top;
    band.y1 = top + 200;
    band.core_y0 = top + 28;
    band.core_y1 = top + 188;
    band.staff_lines = 5;
    band.tab_lines = tab_lines;
    band.first_line = 30;
    band.first_line_centers = {30, 44, 58, 72, 86};
    band.second_line_centers = {136, 152, 168};
    band.top_ink = 120;
    band.bottom_ink = 90;
    return band;
}

FrameBands make_frame(const std::vector<int>& variants, int tab_lines = 4) {
    FrameBands frame;
    for (const int variant : variants) {
        frame.bands.push_back(make_band(static_cast<int>(frame.bands.size()) * 260, tab_lines));
        frame.samples.push_back(make_band_sample(variant));
    }
    frame.ok = true;
    return frame;
}

} // namespace

// 单带重叠必须内容佐证：整带灰度 NCC 由谱线主导，内容不同的两行也能到 0.45 以上；
// 只重叠 1 条带时曾把真实行当重复丢掉（yuai 59-63/64-68）。
TEST_CASE("overlap_band_count: 单带重叠需要行内容佐证，线行相同但内容不同不算重复",
          "[purify][stitch][overlap]") {
    const FrameBands upper = make_frame({0});
    const FrameBands lower = make_frame({1});
    const double band_ncc = aiaomr::purify::detail::band_sample_ncc(
        upper.samples.front(), lower.samples.front());
    CHECK(band_ncc >= 0.45); // 正是旧判据会误判的区间
    CHECK(overlap_band_count(upper, lower) == 0);

    // 内容相同（同一个 variant）时仍判为 1 条重叠带。
    const FrameBands same = make_frame({0});
    CHECK(overlap_band_count(upper, same) == 1);

    // 多条带对齐仍按带级 NCC 选 k（k>=2 不额外要求内容佐证）：尾部一条与下帧首条相同
    // 时只算 1 条重叠；两条都相同才算 2 条。
    const FrameBands upper_two = make_frame({0, 1});
    const FrameBands lower_mixed = make_frame({1, 2});
    CHECK(overlap_band_count(upper_two, lower_mixed) == 1);
    const FrameBands lower_two = make_frame({0, 1});
    CHECK(overlap_band_count(upper_two, lower_two) == 2);
}

// 内容版本来自后续帧时，页归属必须留在首次出现的位置：否则 preserve_input_pages
// 按内容帧切页会把行挪到后面的页里（yuai M26-30 跑到 M31-34 之后）。
TEST_CASE("dedupe_band_sequence: 更完整的后帧副本替换内容但保留首次出现的页分组",
          "[purify][stitch][page-group]") {
    PurifyOptions options;
    options.detect_systems = true;
    options.preserve_input_pages = true;

    std::vector<FrameBands> frames;
    frames.push_back(make_frame({10, 11}, /*tab_lines=*/3)); // 帧 0：两条带（TAB 缺一根）
    frames.push_back(make_frame({12, 13}, /*tab_lines=*/4)); // 帧 1：另外两条
    frames.push_back(make_frame({10}, /*tab_lines=*/4));     // 帧 2：帧 0 首条的更完整副本

    const std::vector<aiaomr::common::Image> images;
    const std::vector<aiaomr::purify::Mask> masks;
    OrderedStitchContext ctx{images, masks, options};
    ctx.frames = frames;

    std::vector<BandRef> sequence;
    const auto add = [&sequence](std::size_t frame, std::size_t band, std::size_t group) {
        BandRef ref;
        ref.frame = frame;
        ref.band = band;
        ref.page_group = group;
        sequence.push_back(ref);
    };
    add(0, 0, 0);
    add(0, 1, 0);
    add(1, 0, 1);
    add(1, 1, 1);
    add(2, 0, 2); // 帧 2 首条 = 帧 0 首条的副本

    const std::vector<BandRef> deduped = dedupe_band_sequence(ctx, sequence);
    REQUIRE(deduped.size() == 4); // 副本被去重
    CHECK(deduped[0].frame == 2);      // 内容版本换成帧 2（TAB 更完整）
    CHECK(deduped[0].page_group == 0); // 页归属仍是首次出现的帧 0
    CHECK(deduped.size() == 4);
    for (std::size_t index = 0; index + 1 < deduped.size(); ++index) {
        CHECK(deduped[index].page_group <= deduped[index + 1].page_group);
    }
}