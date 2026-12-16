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
using aiaomr::purify::detail::ClipEdge;
using aiaomr::purify::detail::dedupe_band_sequence;
using aiaomr::purify::detail::FrameBands;
using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::match_row_bands;
using aiaomr::purify::detail::OrderedStitchContext;
using aiaomr::purify::detail::overlap_band_count;
using aiaomr::purify::detail::resolve_band_crop;
using aiaomr::purify::detail::RowMatch;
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
    sample.pixels.assign(
        static_cast<std::size_t>(sample.width) * static_cast<std::size_t>(sample.height), 255);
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
    // 样本是带自身裁片：first_line/centers 用带内相对坐标加 top，才是帧坐标。
    band.first_line = top + 30;
    band.first_line_centers = {top + 30, top + 44, top + 58, top + 72, top + 86};
    band.second_line_centers = {top + 136, top + 152, top + 168};
    band.top_ink = 120;
    band.bottom_ink = 90;
    return band;
}

FrameBands make_frame(const std::vector<int>& variants, int tab_lines = 4) {
    FrameBands frame;
    for (const int variant : variants) {
        const SystemBand band = make_band(static_cast<int>(frame.bands.size()) * 260, tab_lines);
        frame.samples.push_back(make_band_sample(variant));
        frame.sample_offsets.push_back(band.y0);
        frame.bands.push_back(band);
    }
    frame.ok = true;
    return frame;
}

// 宽样本（1280 → 采样 stride=8、160 列）：模拟视频截图，内容居中，左右任一侧带页框 UI 黑条。
// 两侧黑条不是谱面内容；行 NCC 应忽略页边列，旧实现会被它拉低到匹配失败。
GrayImage make_edge_band_sample(int variant, bool left_edge_bar, bool right_edge_bar) {
    GrayImage sample;
    sample.width = 1280;
    sample.height = 200;
    sample.pixels.assign(
        static_cast<std::size_t>(sample.width) * static_cast<std::size_t>(sample.height), 255);
    const int staff_rows[] = {30, 44, 58, 72, 86};
    for (const int row : staff_rows) {
        paint_block(&sample, 80, row, 1120, 1, 0);
    }
    const int tab_rows[] = {136, 152, 168, 184};
    for (const int row : tab_rows) {
        paint_block(&sample, 80, row, 1120, 1, 0);
    }
    for (int note = 0; note < 6; ++note) {
        const int x = 160 + (note * 296 + variant * 71) % 800;
        const int y = 18 + (note * 13 + variant * 29) % 62;
        paint_block(&sample, x, y, 16, 8, 0);
    }
    for (int digit = 0; digit < 6; ++digit) {
        const int x = 160 + (digit * 232 + variant * 53) % 800;
        const int y = 126 + (digit * 11 + variant * 17) % 54;
        paint_block(&sample, x, y, 16, 12, 0);
    }
    for (int number = 0; number < 4; ++number) {
        paint_block(&sample, 160 + number * 232, 8, 16, 16, 0);
    }
    if (left_edge_bar) {
        paint_block(&sample, 0, 0, 16, sample.height, 0);
    }
    if (right_edge_bar) {
        paint_block(&sample, sample.width - 16, 0, 16, sample.height, 0);
    }
    return sample;
}

} // namespace

TEST_CASE("resolve_band_crop: 上边界跟到相邻系统中点，保住五线外高音", "[purify][stitch][band]") {
    SystemBand previous;
    previous.y0 = 0;
    previous.y1 = 90;
    previous.second_line_centers = {60, 70, 80};

    SystemBand current;
    current.y0 = 200;
    current.y1 = 400;
    current.first_line_centers = {230, 244, 258, 272, 286};
    current.second_line_centers = {300, 316, 332, 348};

    FrameBands frame;
    frame.bands = {previous, current};

    aiaomr::common::Image source;
    source.width = 100;
    source.height = 500;

    BandRef ref;
    ref.band = 1;
    SystemBand crop;
    REQUIRE(resolve_band_crop(ref, frame, source, &crop));

    // 固定 3.5 线距会裁到 181；高音/加线可以长到上一条系统 TAB 尾与五线中点 155 附近。
    CHECK(crop.y0 <= 170);
    CHECK(crop.y0 < 181);
}

TEST_CASE("match_row_bands: 帧底 staff-only 残带匹配完整行", "[purify][stitch][overlap]") {
    // 帧底切掉 TAB、只剩 staff 的残带与下一帧完整行结构不一致，但内容相同；
    // 不做去重会让 partial 和完整行都留在拼页上（da_shi 52-56/57-62 等）。
    const GrayImage full_sample = make_band_sample(0);
    GrayImage clipped_sample = full_sample;
    clipped_sample.height = 110;
    clipped_sample.pixels.resize(static_cast<std::size_t>(clipped_sample.width) *
                                 static_cast<std::size_t>(clipped_sample.height));
    const SystemBand full_band = make_band(0, 4);
    SystemBand clipped_band = make_band(0, 0);
    clipped_band.y1 = 110;

    const RowMatch match = match_row_bands(clipped_sample, clipped_band, clipped_band.y0,
                                           full_sample, full_band, full_band.y0);
    CAPTURE(match.content, match.number);
    CHECK(match.structure);
    CHECK(match.matched);

    const GrayImage other_sample = make_band_sample(1);
    CHECK_FALSE(match_row_bands(clipped_sample, clipped_band, clipped_band.y0, other_sample,
                                full_band, full_band.y0)
                    .matched);
}

TEST_CASE("match_row_bands: 帧底只留两根 TAB 线的残带匹配完整行", "[purify][stitch][overlap]") {
    // 页底常把 TAB 块切掉一半（4 根剩 2 根），tab_lines 差 2，行结构判据会拒绝；
    // 这仍是同一条系统，必须靠贴页边 + 内容 NCC 放行，否则跨帧会留下重复系统。
    const GrayImage full_sample = make_band_sample(0);
    GrayImage clipped_sample = full_sample;
    clipped_sample.height = 160;
    clipped_sample.pixels.resize(static_cast<std::size_t>(clipped_sample.width) *
                                 static_cast<std::size_t>(clipped_sample.height));
    const SystemBand full_band = make_band(0, 4);
    SystemBand clipped_band = make_band(0, 2);
    clipped_band.y1 = 160;
    clipped_band.core_y1 = 158;
    clipped_band.clip_edge = ClipEdge::kBottom;

    const RowMatch match = match_row_bands(clipped_sample, clipped_band, clipped_band.y0,
                                           full_sample, full_band, full_band.y0);
    CAPTURE(match.content, match.number);
    CHECK(match.structure);
    CHECK(match.matched);

    const GrayImage other_sample = make_band_sample(1);
    CHECK_FALSE(match_row_bands(clipped_sample, clipped_band, clipped_band.y0, other_sample,
                                full_band, full_band.y0)
                    .matched);
}

TEST_CASE("match_row_bands: 帧底少一根 staff 线的残带只在放宽模式匹配",
          "[purify][stitch][overlap]") {
    // 帧底把第五条 staff 线连同 TAB 一起切掉；严格模式（相邻帧重叠检测）必须拒绝，
    // 放宽模式（全序列去重）才能靠号行+内容确认是同一行。
    const GrayImage full_sample = make_band_sample(0);
    GrayImage gap_sample = full_sample;
    gap_sample.height = 80;
    gap_sample.pixels.resize(static_cast<std::size_t>(gap_sample.width) *
                             static_cast<std::size_t>(gap_sample.height));
    const SystemBand full_band = make_band(20, 4);
    SystemBand gap_band = make_band(20, 0);
    gap_band.y1 = 100;
    gap_band.core_y1 = 98;
    gap_band.staff_lines = 4;
    gap_band.first_line = 50;
    gap_band.first_line_centers = {50, 64, 78, 92};
    gap_band.clip_edge = ClipEdge::kBottom;

    const RowMatch strict = match_row_bands(gap_sample, gap_band, 20, full_sample, full_band, 20);
    CHECK_FALSE(strict.structure);
    CHECK_FALSE(strict.matched);

    const RowMatch relaxed =
        match_row_bands(gap_sample, gap_band, 20, full_sample, full_band, 20, true);
    CAPTURE(relaxed.content, relaxed.number);
    CHECK(relaxed.structure);
    CHECK(relaxed.staff_line_gap);
    CHECK(relaxed.matched);

    // 内容不同的行仍拒绝；号行高度不一致（方向/相位不对）也拒绝。
    CHECK_FALSE(match_row_bands(gap_sample, gap_band, 20, make_band_sample(1), full_band, 20, true)
                    .matched);
    SystemBand shifted_band = full_band;
    shifted_band.first_line += 8;
    shifted_band.first_line_centers = {58, 72, 86, 100, 114};
    CHECK_FALSE(
        match_row_bands(gap_sample, gap_band, 20, full_sample, shifted_band, 20, true).matched);
}

TEST_CASE("dedupe_band_sequence: 缺一根 staff 线的残带由完整副本替换并保留页分组",
          "[purify][stitch][page-group]") {
    PurifyOptions options;
    options.detect_systems = true;
    options.preserve_input_pages = true;

    const GrayImage full_sample = make_band_sample(0);
    GrayImage gap_sample = full_sample;
    gap_sample.height = 80;
    gap_sample.pixels.resize(static_cast<std::size_t>(gap_sample.width) *
                             static_cast<std::size_t>(gap_sample.height));
    SystemBand gap_band = make_band(20, 0);
    gap_band.y1 = 100;
    gap_band.core_y1 = 98;
    gap_band.staff_lines = 4;
    gap_band.first_line = 50;
    gap_band.first_line_centers = {50, 64, 78, 92};
    gap_band.clip_edge = ClipEdge::kBottom;

    std::vector<FrameBands> frames(2);
    frames[0].bands.push_back(gap_band);
    frames[0].samples.push_back(gap_sample);
    frames[0].sample_offsets.push_back(20);
    frames[0].ok = true;
    frames[1].bands.push_back(make_band(20, 4));
    frames[1].samples.push_back(full_sample);
    frames[1].sample_offsets.push_back(20);
    frames[1].ok = true;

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
    add(1, 0, 1);

    const std::vector<BandRef> deduped = dedupe_band_sequence(ctx, sequence);
    REQUIRE(deduped.size() == 1);
    CHECK(deduped.front().frame == 1);
    CHECK(deduped.front().band == 0);
    CHECK(deduped.front().page_group == 0);
    CHECK(ctx.out.warnings.size() == 1);
    CHECK(ctx.out.warnings.front().code == "system_duplicate_dropped");
}

// 单带重叠必须内容佐证：整带灰度 NCC 由谱线主导，内容不同的两行也能到 0.45 以上；
// 只重叠 1 条带时曾把真实行当重复丢掉（yuai 59-63/64-68）。
TEST_CASE("overlap_band_count: 单带重叠需要行内容佐证，线行相同但内容不同不算重复",
          "[purify][stitch][overlap]") {
    const FrameBands upper = make_frame({0});
    const FrameBands lower = make_frame({1});
    const double band_ncc =
        aiaomr::purify::detail::band_sample_ncc(upper.samples.front(), lower.samples.front());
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
    // 帧 0 首条 TAB 缺一根；相邻帧 1 的首条是同一行的更完整副本（与帧 0 重叠一条带），
    // 后随帧 1 自己的新行。跨帧去重只比较相邻页分组，所以副本必须来自相邻帧。
    frames.push_back(make_frame({10}, /*tab_lines=*/3));
    frames.push_back(make_frame({10, 12}, /*tab_lines=*/4));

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
    add(1, 0, 1); // 帧 1 首条 = 帧 0 首条的副本（更完整）
    add(1, 1, 1); // 帧 1 自己的新行

    const std::vector<BandRef> deduped = dedupe_band_sequence(ctx, sequence);
    REQUIRE(deduped.size() == 2);      // 副本被去重
    CHECK(deduped[0].frame == 1);      // 内容版本换成帧 1（TAB 更完整）
    CHECK(deduped[0].page_group == 0); // 页归属仍是首次出现的帧 0
    CHECK(deduped[1].frame == 1);
    CHECK(deduped[1].band == 1);
    CHECK(deduped[1].page_group == 1);
    for (std::size_t index = 0; index + 1 < deduped.size(); ++index) {
        CHECK(deduped[index].page_group <= deduped[index + 1].page_group);
    }
}

TEST_CASE("dedupe_band_sequence: 相隔多页的相同乐句不按行内容去重",
          "[purify][stitch][page-group]") {
    PurifyOptions options;
    options.detect_systems = true;
    options.preserve_input_pages = true;

    // 帧 0 与帧 2 相隔一页、乐句相同（反复段）；这是不同物理行，不能当副本丢掉。
    std::vector<FrameBands> frames;
    frames.push_back(make_frame({0}));
    frames.push_back(make_frame({1}));
    frames.push_back(make_frame({0}));

    const std::vector<aiaomr::common::Image> images;
    const std::vector<aiaomr::purify::Mask> masks;
    OrderedStitchContext ctx{images, masks, options};
    ctx.frames = frames;

    std::vector<BandRef> sequence;
    for (std::size_t frame = 0; frame < frames.size(); ++frame) {
        BandRef ref;
        ref.frame = frame;
        ref.band = 0;
        ref.page_group = frame;
        sequence.push_back(ref);
    }
    const std::vector<BandRef> deduped = dedupe_band_sequence(ctx, sequence);
    CHECK(deduped.size() == 3);
    CHECK(ctx.out.warnings.empty());
}

TEST_CASE("match_row_bands: 页边 UI 条不计入行内容/号行 NCC", "[purify][stitch][edge]") {
    const GrayImage left_edge = make_edge_band_sample(0, /*left_edge_bar=*/true, false);
    const GrayImage right_edge = make_edge_band_sample(0, false, /*right_edge_bar=*/true);
    const SystemBand band = make_band(30, 4); // first_line=60；样本首行是 y=30 → 相对 30

    const RowMatch match = match_row_bands(left_edge, band, band.y0, right_edge, band, band.y0);
    CHECK(match.structure);
    CHECK(match.content >= 0.90);
    CHECK(match.number >= 0.82);
    CHECK(match.matched);

    // 内容不同的两行即使页边条相同也不能匹配。
    const GrayImage other = make_edge_band_sample(1, false, /*right_edge_bar=*/true);
    CHECK_FALSE(match_row_bands(left_edge, band, band.y0, other, band, band.y0).matched);
}
