#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../stitch/overlap.hpp"
#include "../../stitch/system.hpp"
#include "../../stitch/system_internal.hpp"
#include "../../system/detect.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

namespace {

using aiaomr::common::Image;
using aiaomr::purify::Mask;
using aiaomr::purify::PurifyOptions;
using aiaomr::purify::StitchDomain;
using aiaomr::purify::PurifyWarning;
using aiaomr::purify::detail::detect_system_bands;
using aiaomr::purify::detail::detect_system_bands_by_spacing;
using aiaomr::purify::detail::extract_bands;
using aiaomr::purify::detail::GrayImage;
using aiaomr::purify::detail::overlap_band_count;
using aiaomr::purify::detail::stitch_systems;
using aiaomr::purify::detail::StitchOutput;
using aiaomr::purify::detail::SystemBand;
using aiaomr::purify::detail::to_gray;

constexpr int kWidth = 600;
constexpr int kStaffSpacing = 13;
constexpr int kTabSpacing = 20;
constexpr int kStaffLines = 5;
constexpr int kTabLines = 4;

Image blank_page(int width, int height) {
    Image image;
    image.width = width;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(image.byte_size(), 255);
    return image;
}

void paint_dark(Image& image, int x, int y, int width, int height) {
    for (int row = std::max(0, y); row < std::min(image.height, y + height); ++row) {
        for (int col = std::max(0, x); col < std::min(image.width, x + width); ++col) {
            uint8_t* pixel = image.pixel(col, row);
            pixel[0] = 0;
            pixel[1] = 0;
            pixel[2] = 0;
        }
    }
}

void paint_line(Image& image, int y) {
    paint_dark(image, 40, y, image.width - 80, 1);
}

// 一条系统：号行数字块 + staff 五线 + TAB 四弦；variant 决定音符/小节线排布，让不同
// 系统的墨迹纹理各不相同（真实谱面里系统内容不同，带级 NCC 才能区分它们）。
void paint_system(Image& image, int top, int staff_spacing, int tab_spacing, int variant) {
    constexpr int kNumberHeight = 18;
    const int number_top = top - kNumberHeight - 6;
    for (int digit = 0; digit < 5; ++digit) {
        paint_dark(image, 40 + digit * 100, number_top, 18, kNumberHeight);
    }
    for (int line = 0; line < kStaffLines; ++line) {
        paint_line(image, top + line * staff_spacing);
    }
    const int staff_bottom = top + (kStaffLines - 1) * staff_spacing;
    const int tab_top = staff_bottom + 60;
    for (int line = 0; line < kTabLines; ++line) {
        paint_line(image, tab_top + line * tab_spacing);
    }
    // 符头/符干与 TAB 数字：按 variant 分散，制造只属于这条系统的墨迹纹理。
    for (int note = 0; note < 14; ++note) {
        const int x = 40 + (note * 137 + variant * 211) % 500;
        const int y = top + (note * 7 + variant * 3) % 44;
        paint_dark(image, x, y, 14, 10);
        paint_dark(image, x + 6, y - 14, 2, 14);
    }
    for (int digit = 0; digit < 12; ++digit) {
        const int x = 50 + (digit * 167 + variant * 89) % 520;
        const int y = tab_top + (digit * 11 + variant * 5) % 50;
        paint_dark(image, x, y, 10, 14);
    }
    // 小节线（竖直 2px），位置随 variant 变化。
    for (int bar = 0; bar < 4; ++bar) {
        const int x = 70 + (bar * 127 + variant * 53) % 480;
        paint_dark(image, x, top - 10, 2, staff_bottom - top + 30);
    }
}

// 造测试用“整页”：5 条内容各不相同的系统 + 第 3 条系统被帧底切开。
Image make_page_canvas() {
    Image canvas = blank_page(kWidth, 1400);
    const int tops[] = {40, 310, 560, 830, 1110};
    for (int index = 0; index < 5; ++index) {
        paint_system(canvas, tops[index], kStaffSpacing, kTabSpacing, index);
    }
    return canvas;
}

// 从上帧裁出 [y0, y0+height) 行。
Image crop_rows(const Image& image, int y0, int height) {
    Image out = blank_page(image.width, height);
    const int copy_height = std::min(height, std::max(0, image.height - y0));
    for (int y = 0; y < copy_height; ++y) {
        const uint8_t* source = image.row(y0 + y);
        std::copy(source, source + image.stride(), out.row(y));
    }
    return out;
}

StitchOutput run_stitch(const std::vector<Image>& frames) {
    PurifyOptions options;
    // P2.5 合并在系统识别路径上生效；默认关闭路径输出与 P2 保持逐字节一致。
    options.detect_systems = true;
    // 这些用例测旧顺序路径（P2.5、prepend、相邻去重）；行模式在下面的用例里单独测。
    options.stitch_domain = StitchDomain::kOrderedSequence;
    // 这些用例测旧路径的跨帧打包（preserve=false），页边界新语义见 page-boundary 用例。
    options.preserve_input_pages = false;
    const std::vector<Mask> masks;
    return stitch_systems(frames, masks, options);
}

StitchOutput run_stitch_rows(const std::vector<Image>& frames) {
    PurifyOptions options;
    options.detect_systems = true;
    options.stitch_domain = StitchDomain::kVideoRow;
    const std::vector<Mask> masks;
    return stitch_systems(frames, masks, options);
}

// 默认配置（row_mode=true 且不强制）：有序输入应自动回旧顺序路径，乱序才走行模式。
StitchOutput run_stitch_domain(const std::vector<Image>& frames, StitchDomain domain) {
    PurifyOptions options;
    options.detect_systems = true;
    options.stitch_domain = domain;
    options.preserve_input_pages = false;   // 分派等价用例按旧跨帧打包口径比较
    const std::vector<Mask> masks;
    return stitch_systems(frames, masks, options);
}

int count_warnings(const StitchOutput& out, const std::string& code) {
    return static_cast<int>(std::count_if(
        out.warnings.begin(), out.warnings.end(),
        [&code](const PurifyWarning& warning) { return warning.code == code; }));
}

const PurifyWarning* find_warning(const StitchOutput& out, const std::string& code) {
    const auto found = std::find_if(
        out.warnings.begin(), out.warnings.end(),
        [&code](const PurifyWarning& warning) { return warning.code == code; });
    return found == out.warnings.end() ? nullptr : &*found;
}

int dark_pixels(const Image& image, int y0, int y1) {
    int count = 0;
    for (int y = std::max(0, y0); y < std::min(image.height, y1); ++y) {
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = image.pixel(x, y);
            count += (pixel[0] == 0) ? 1 : 0;
        }
    }
    return count;
}

std::vector<SystemBand> page_bands(const Image& page) {
    return detect_system_bands(to_gray(page));
}

// 行模式打包页的行间距/块间距与拼接帧不同，用结构判定（按线距）复检行数与行结构。
std::vector<SystemBand> page_bands_structured(const Image& page) {
    return detect_system_bands_by_spacing(to_gray(page));
}

}  // namespace

TEST_CASE("system merge: 帧缝切在同一条系统中间时合并并保留号行", "[purify][system][merge]") {
    const Image canvas = make_page_canvas();
    // 上帧到第 3 条系统的 staff 前两线就结束；下帧从第 3 条系统的号行底部开始。
    const Image upper = crop_rows(canvas, 0, 580);
    const Image lower = crop_rows(canvas, 545, 720);
    std::vector<Image> frames{upper, lower};

    // 前置条件：上帧丢掉帧底半系统（只剩 2 个带），下帧首带贴帧顶、行结构完整但号行被切。
    const auto upper_bands = extract_bands(upper);
    const auto lower_bands = extract_bands(lower);
    REQUIRE(upper_bands.ok);
    REQUIRE(lower_bands.ok);
    REQUIRE(upper_bands.bands.size() == 2);
    REQUIRE(lower_bands.bands.size() == 3);
    CHECK(overlap_band_count(upper_bands, lower_bands) == 0);
    CHECK(lower_bands.bands.front().y0 <= 6);

    const StitchOutput out = run_stitch(frames);
    REQUIRE(out.pages.size() == 1);
    CHECK(count_warnings(out, "system_merged_across_frames") == 1);
    CHECK(count_warnings(out, "system_merge_uncertain") == 0);
    const aiaomr::purify::detail::StitchedPage& page = out.pages.front();
    REQUIRE(page.system_origins.size() == 1);
    const aiaomr::purify::SystemOrigin& origin = page.system_origins.front();
    // 契约 §5.1：两条 merged_from；merged_from 非空时 confidence < 1.0。
    REQUIRE(origin.merged_from.size() == 2);
    CHECK(origin.merged_from[0].frame == 0);
    CHECK(origin.merged_from[1].frame == 1);
    CHECK(origin.merged_from[0].y1 > origin.merged_from[0].y0);
    CHECK(origin.merged_from[1].y1 > origin.merged_from[1].y0);
    CHECK(origin.merge_confidence > 0.0);
    CHECK(origin.merge_confidence <= 1.0);
    CHECK(origin.merge_confidence < 1.0);

    // 合并后 band 是页坐标矩形，包含“号行 + 完整 staff 五线 + TAB 四弦”。
    CHECK(origin.band.y >= 0);
    CHECK(origin.band.y1() <= page.image.height);
    CHECK(origin.band.height > 200);
    const Image band_image =
        aiaomr::common::crop_region(page.image, origin.band);
    const auto detected = detect_system_bands_by_spacing(to_gray(band_image));
    REQUIRE(detected.size() == 1);
    CHECK(detected[0].staff_lines == kStaffLines);
    CHECK(detected[0].tab_lines == kTabLines);

    // 号行像素保留：上帧缺失带（号行）原样出现在合并带顶部。
    const int strip_height = origin.merged_from[0].y1 - origin.merged_from[0].y0;
    const int expected_ink = dark_pixels(canvas, origin.merged_from[0].y0,
                                         origin.merged_from[0].y1);
    const int merged_ink = dark_pixels(page.image, origin.band.y,
                                       origin.band.y + strip_height);
    CHECK(expected_ink > 0);
    CHECK(merged_ink == expected_ink);

    // 合并只补内容不丢系统：原上帧 2 条 + 合并后 1 条 + 下帧 2 条 = 5 条。
    CHECK(page_bands(page.image).size() == 5);
}

TEST_CASE("system merge: 完整重复帧走去重，不合并、记 duplicate_dropped", "[purify][system][merge]") {
    const Image canvas = make_page_canvas();
    // 上帧在第 2 条系统 TAB 前被截断（staff 5 线、TAB 0 弦）；下帧是完整副本。
    const Image upper = crop_rows(canvas, 0, 400);
    const Image lower = crop_rows(canvas, 0, 600);
    std::vector<Image> frames{upper, lower};
    const auto upper_bands = extract_bands(upper);
    const auto lower_bands = extract_bands(lower);
    REQUIRE(upper_bands.ok);
    REQUIRE(lower_bands.ok);
    REQUIRE(overlap_band_count(upper_bands, lower_bands) == 2);

    const StitchOutput out = run_stitch(frames);
    REQUIRE(out.pages.size() == 1);
    CHECK(count_warnings(out, "system_duplicate_dropped") == 2);
    CHECK(count_warnings(out, "system_merged_across_frames") == 0);
    CHECK(count_warnings(out, "system_merge_uncertain") == 0);
    const aiaomr::purify::detail::StitchedPage& page = out.pages.front();
    CHECK(page.system_origins.empty());
    // 更完整的一条（下帧的完整 TAB 版本）被保留：页里 2 条系统且都含完整 TAB。
    const auto bands = page_bands(page.image);
    REQUIRE(bands.size() == 2);
    CHECK(bands[1].staff_lines == kStaffLines);
    CHECK(bands[1].tab_lines == kTabLines);
}

TEST_CASE("system merge: 无关帧不合并、内容不丢、记 merge_uncertain", "[purify][system][merge]") {
    const Image canvas = make_page_canvas();
    const Image upper = crop_rows(canvas, 0, 620);
    // 下帧是另一页：行距不同、号行几乎被切光、宽度也不同，像素对不上但首带仍贴帧顶。
    Image other = blank_page(kWidth * 2, 620);
    paint_system(other, 8, 18, 24, 7);
    paint_system(other, 350, 18, 24, 8);
    std::vector<Image> frames{upper, other};
    const auto upper_bands = extract_bands(upper);
    const auto other_bands = extract_bands(other);
    REQUIRE(upper_bands.ok);
    REQUIRE(other_bands.ok);
    REQUIRE(upper_bands.bands.size() == 2);
    REQUIRE(other_bands.bands.size() == 2);
    REQUIRE(overlap_band_count(upper_bands, other_bands) == 0);
    CHECK(other_bands.bands.front().y0 <= 6);

    const StitchOutput out = run_stitch(frames);
    REQUIRE(out.pages.size() == 1);
    CHECK(count_warnings(out, "system_merge_uncertain") == 1);
    CHECK(count_warnings(out, "system_merged_across_frames") == 0);
    const aiaomr::purify::detail::StitchedPage& page = out.pages.front();
    CHECK(page.system_origins.empty());
    // 不丢内容：两帧 2+2 条系统都进了拼接页，sources 记录两帧。
    CHECK(page_bands(page.image).size() == 4);
    REQUIRE(page.sources.size() == 2);
    CHECK(page.sources[0] == 0);
    CHECK(page.sources[1] == 1);
}

TEST_CASE("row mode: 乱序帧只保留完整行、跨帧去重后打包成页", "[purify][system][row]") {
    CHECK(PurifyOptions{}.row_mode);
    const Image canvas = make_page_canvas();
    // 上帧含系统 0/1/2 完整、系统 3 只露 staff（TAB 被帧底切掉）；
    // 下帧从系统 1 的 TAB 尾巴开始，含系统 2/3/4 完整。两帧乱序输入。
    const Image upper = crop_rows(canvas, 0, 900);
    const Image lower = crop_rows(canvas, 400, 1000);
    const std::vector<Image> ordered{upper, lower};
    const std::vector<Image> shuffled{lower, upper};

    const StitchOutput ordered_out = run_stitch_rows(ordered);
    REQUIRE_FALSE(ordered_out.pages.empty());
    // 完整行 0/1/2 + 2/3/4 去重后 = 5 条；乱序输入也是 5 条。
    const auto total_rows = [](const StitchOutput& out) {
        int rows = 0;
        for (const aiaomr::purify::detail::StitchedPage& page : out.pages) {
            rows += static_cast<int>(page_bands_structured(page.image).size());
        }
        return rows;
    };
    CHECK(total_rows(ordered_out) == 5);
    const StitchOutput shuffled_out = run_stitch_rows(shuffled);
    CHECK(total_rows(shuffled_out) == 5);
    // 系统 2 在两帧都完整 → 只留一份；被帧底/帧顶切半的行由同一行的完整观测覆盖
    // （row_partial_covered）或判为无法合并（row_partial_unmerged），不再静默丢弃。
    CHECK(count_warnings(ordered_out, "row_duplicate_dropped") == 1);
    CHECK(count_warnings(ordered_out, "row_partial_covered") +
              count_warnings(ordered_out, "row_partial_unmerged") >=
          1);
    CHECK(count_warnings(shuffled_out, "row_duplicate_dropped") == 1);
    // 打包后的每一行都保持完整 staff 五线 + TAB 四弦。
    for (const aiaomr::purify::detail::StitchedPage& page : shuffled_out.pages) {
        for (const SystemBand& band : page_bands_structured(page.image)) {
            CHECK(band.staff_lines == kStaffLines);
            CHECK(band.tab_lines == kTabLines);
        }
    }
    // 确定性：同输入重复运行，页数/页高/行数完全一致。
    const StitchOutput again = run_stitch_rows(shuffled);
    REQUIRE(again.pages.size() == shuffled_out.pages.size());
    for (std::size_t index = 0; index < again.pages.size(); ++index) {
        CHECK(again.pages[index].image.height == shuffled_out.pages[index].image.height);
    }
    // M1 assembly dump：只读诊断 JSON（schema/observation ID/行数一致），不参与拼接输出。
    REQUIRE_FALSE(ordered_out.assembly_json.empty());
    const aiaomr::common::Json assembly =
        aiaomr::common::Json::parse(ordered_out.assembly_json);
    CHECK(assembly.at("schema_version") == 1);
    CHECK(assembly.at("layer") == "purify_stitch_assembly");
    CHECK(assembly.at("domain") == "video_row");
    CHECK(assembly.at("metrics").at("unique_rows") == total_rows(ordered_out));
    CHECK(assembly.at("output_rows").size() ==
          static_cast<std::size_t>(total_rows(ordered_out)));
    REQUIRE_FALSE(assembly.at("fragments").empty());
    for (const aiaomr::common::Json& fragment : assembly.at("fragments")) {
        CHECK(fragment.at("observation_id").get<std::string>().rfind("f", 0) == 0);
        CHECK(fragment.at("content_hash").get<std::string>().size() == 8);
    }
}

TEST_CASE("stitch_domain 显式分派：ordered_sequence 走旧路径、video_row 走行模式",
          "[purify][system][row][domain]") {
    const Image canvas = make_page_canvas();
    const Image upper = crop_rows(canvas, 0, 900);
    const Image lower = crop_rows(canvas, 400, 1000);
    const std::vector<Image> ordered{upper, lower};

    // ordered_sequence：直接旧顺序拼接，不产生行模式 warning、输出与 row_mode=false 一致。
    const StitchOutput auto_ordered = run_stitch_domain(ordered, StitchDomain::kOrderedSequence);
    CHECK(count_warnings(auto_ordered, "row_mode_packed") == 0);
    CHECK(count_warnings(auto_ordered, "row_partial_merged") == 0);
    CHECK(count_warnings(auto_ordered, "row_partial_covered") == 0);
    CHECK(count_warnings(auto_ordered, "row_partial_unmerged") == 0);
    CHECK(count_warnings(auto_ordered, "row_duplicate_dropped") == 0);
    const StitchOutput old_path = run_stitch(ordered);
    REQUIRE(auto_ordered.pages.size() == old_path.pages.size());
    for (std::size_t index = 0; index < auto_ordered.pages.size(); ++index) {
        CHECK(auto_ordered.pages[index].image.height == old_path.pages[index].image.height);
        CHECK(auto_ordered.pages[index].image.width == old_path.pages[index].image.width);
    }

    // video_row：显式声明为视频截图，直接走行模式（无需顺序检测）。
    Image other = blank_page(kWidth, 900);
    paint_system(other, 60, 18, 24, 21);
    paint_system(other, 380, 18, 24, 22);
    paint_system(other, 700, 18, 24, 23);
    const std::vector<Image> shuffled{other, upper};
    const StitchOutput auto_shuffled = run_stitch_domain(shuffled, StitchDomain::kVideoRow);
    CHECK(count_warnings(auto_shuffled, "row_mode_packed") == 1);
}

namespace {

StitchOutput run_ordered_domain(const std::vector<Image>& frames, bool preserve_input_pages,
                                int max_side_px = 0) {
    PurifyOptions options;
    options.detect_systems = true;
    options.stitch_domain = StitchDomain::kOrderedSequence;
    options.preserve_input_pages = preserve_input_pages;
    if (max_side_px > 0) {
        options.page_max_side_px = max_side_px;
    }
    const std::vector<Mask> masks;
    return stitch_systems(frames, masks, options);
}

}  // namespace

TEST_CASE("ordered_sequence preserve_input_pages: 每页来源 frame 唯一、页序=输入序、尺寸≤max_side",
          "[purify][system][page-boundary]") {
    const Image canvas = make_page_canvas();
    const Image upper = crop_rows(canvas, 0, 900);
    const Image lower = crop_rows(canvas, 400, 1000);
    const std::vector<Image> frames{upper, lower};

    const StitchOutput preserved = run_ordered_domain(frames, /*preserve_input_pages=*/true);
    REQUIRE_FALSE(preserved.pages.empty());
    int previous_source = -1;
    for (const aiaomr::purify::detail::StitchedPage& page : preserved.pages) {
        REQUIRE(page.sources.size() == 1);          // 每页只含一个输入 frame
        const int source = page.sources.front();
        CHECK(source >= previous_source);           // 页序=输入页序（同帧内允许多页）
        previous_source = source;
        CHECK(page.image.height <= effective_page_max_side(PurifyOptions{}));
        CHECK(page.image.width <= effective_page_max_side(PurifyOptions{}));
    }

    // 关闭开关：仍可能按 max_side 跨帧打包（旧视频滚动语料行为），页数更少。
    const StitchOutput packed = run_ordered_domain(frames, /*preserve_input_pages=*/false);
    REQUIRE_FALSE(packed.pages.empty());
    CHECK(packed.pages.size() < preserved.pages.size());
}

TEST_CASE("ordered_sequence preserve_input_pages: 单帧超高按 max_side 在帧内切页",
          "[purify][system][page-boundary]") {
    Image tall = blank_page(400, 1400);
    const int tops[] = {40, 310, 560, 830, 1110};
    for (int index = 0; index < 5; ++index) {
        paint_system(tall, tops[index], kStaffSpacing, kTabSpacing, index);
    }
    const std::vector<Image> frames{tall};
    const StitchOutput stitched = run_ordered_domain(frames, /*preserve_input_pages=*/true,
                                                     /*max_side_px=*/500);
    REQUIRE(stitched.pages.size() >= 2);            // 单帧超高：帧内切页
    for (const aiaomr::purify::detail::StitchedPage& page : stitched.pages) {
        REQUIRE(page.sources.size() == 1);
        CHECK(page.sources.front() == 0);           // 所有页仍来自同一输入帧
        CHECK(page.image.height <= 500);
        CHECK(page.image.width <= 500);
    }

    // 空输入/单帧边界：空输入不产页；单帧小图产 1 页。
    const std::vector<Image> empty;
    CHECK(run_ordered_domain(empty, true).pages.empty());
    const std::vector<Image> single{crop_rows(tall, 0, 500)};
    const StitchOutput one = run_ordered_domain(single, true);
    REQUIRE(one.pages.size() == 1);
    CHECK(one.pages.front().sources.size() == 1);
    CHECK(one.pages.front().sources.front() == 0);
}

TEST_CASE("ordered_sequence preserve: 不同宽输入页使用各自宽度且不超过 max_side",
          "[purify][system][page-boundary]") {
    Image wide = blank_page(420, 700);
    paint_system(wide, 60, kStaffSpacing, kTabSpacing, 1);
    paint_system(wide, 330, kStaffSpacing, kTabSpacing, 2);
    Image narrow = blank_page(360, 700);
    paint_system(narrow, 60, kStaffSpacing, kTabSpacing, 3);
    paint_system(narrow, 330, kStaffSpacing, kTabSpacing, 4);
    const std::vector<Image> frames{wide, narrow};
    const StitchOutput out = run_ordered_domain(frames, /*preserve_input_pages=*/true);
    REQUIRE(out.pages.size() >= 2);
    CHECK(out.pages.front().image.width == 420);   // 不取全局 min(360)
    CHECK(out.pages.back().image.width == 360);
    for (const aiaomr::purify::detail::StitchedPage& page : out.pages) {
        CHECK(page.image.width <= effective_page_max_side(PurifyOptions{}));
        CHECK(page.image.height <= effective_page_max_side(PurifyOptions{}));
    }
}

TEST_CASE("band 留白语义：按源页高比例（记录 task-67 归一前的行为）",
          "[purify][system][page-boundary]") {
    // 页高比例 6%/5%，最小值 24/18；preserve_input_pages 下一页高≈输入图高，留白随输入页变化。
    CHECK(aiaomr::purify::detail::band_extra_top(1440) ==
          static_cast<int>(std::lround(1440 * 0.06)));
    CHECK(aiaomr::purify::detail::band_extra_bottom(1440) ==
          static_cast<int>(std::lround(1440 * 0.05)));
    CHECK(aiaomr::purify::detail::band_extra_top(200) == 24);
    CHECK(aiaomr::purify::detail::band_extra_bottom(200) == 18);
    CHECK(aiaomr::purify::detail::band_extra_top(1440) >
          aiaomr::purify::detail::band_extra_top(700));
}

TEST_CASE("cut plan Phase A: plan 期望页边界/来源与实际上报一致（仅诊断）",
          "[purify][system][cut-plan]") {
    const Image canvas = make_page_canvas();
    const Image upper = crop_rows(canvas, 0, 900);
    const Image lower = crop_rows(canvas, 400, 1000);
    const Image third = crop_rows(canvas, 800, 600);
    const std::vector<Image> two{upper, lower};
    const std::vector<Image> three{upper, lower, third};
    const std::vector<Image> single{upper};

    const StitchOutput ordered_legacy = run_stitch(two);          // preserve=false（legacy）
    CHECK(count_warnings(ordered_legacy, "cut_plan_mismatch") == 0);
    const StitchOutput ordered_preserve =
        run_ordered_domain(two, /*preserve_input_pages=*/true);
    CHECK(count_warnings(ordered_preserve, "cut_plan_mismatch") == 0);
    const StitchOutput three_preserve =
        run_ordered_domain(three, /*preserve_input_pages=*/true);
    CHECK(count_warnings(three_preserve, "cut_plan_mismatch") == 0);
    const StitchOutput three_legacy =
        run_ordered_domain(three, /*preserve_input_pages=*/false);
    CHECK(count_warnings(three_legacy, "cut_plan_mismatch") == 0);
    const StitchOutput single_out =
        run_ordered_domain(single, /*preserve_input_pages=*/true);
    CHECK(count_warnings(single_out, "cut_plan_mismatch") == 0);
}

TEST_CASE("cut-plan 接线回归：不同宽输入帧不越界，页宽=该页输入帧宽",
          "[purify][system][cut-plan]") {
    Image wide = blank_page(420, 700);
    paint_system(wide, 60, kStaffSpacing, kTabSpacing, 1);
    paint_system(wide, 330, kStaffSpacing, kTabSpacing, 2);
    Image narrow = blank_page(360, 700);
    paint_system(narrow, 60, kStaffSpacing, kTabSpacing, 3);
    paint_system(narrow, 330, kStaffSpacing, kTabSpacing, 4);
    const std::vector<Image> frames{wide, narrow};
    const PurifyOptions defaults;
    const StitchOutput preserved =
        run_ordered_domain(frames, /*preserve_input_pages=*/true);
    REQUIRE_FALSE(preserved.pages.empty());
    for (const auto& page : preserved.pages) {
        REQUIRE(page.sources.size() == 1);   // 一输入图一页
        CHECK(page.cut_preserve_input_pages);
        CHECK(page.cut_first_band >= 0);
        CHECK(page.cut_last_band >= page.cut_first_band);
        CHECK(page.image.width <= effective_page_max_side(defaults));
        CHECK(page.image.height <= effective_page_max_side(defaults));
    }
    CHECK(preserved.pages.front().image.width == 420);
    CHECK(preserved.pages.back().image.width == 360);
    CHECK(preserved.pages.front().cut_page_index == 0);

    // legacy：可跨帧打包，页序仍按输入序（不崩、尺寸不超 max）。
    const StitchOutput legacy = run_ordered_domain(frames, /*preserve_input_pages=*/false);
    REQUIRE_FALSE(legacy.pages.empty());
    for (const auto& page : legacy.pages) {
        CHECK_FALSE(page.cut_preserve_input_pages);
        CHECK(page.image.width <= effective_page_max_side(defaults));
        CHECK(page.image.height <= effective_page_max_side(defaults));
    }
}

TEST_CASE("preserve 页序单调（多帧重叠/merge 回归）：page_sources 不穿插",
          "[purify][system][cut-plan]") {
    const Image canvas = make_page_canvas();
    const std::vector<Image> frames{
        crop_rows(canvas, 0, 900), crop_rows(canvas, 350, 900),
        crop_rows(canvas, 700, 700), crop_rows(canvas, 300, 800)};
    const StitchOutput out = run_ordered_domain(frames, /*preserve_input_pages=*/true);
    REQUIRE_FALSE(out.pages.empty());
    int previous_source = -1;
    for (const auto& page : out.pages) {
        REQUIRE(page.sources.size() == 1);              // 每页只含一个输入 frame
        CHECK(page.cut_preserve_input_pages);
        CHECK(page.sources.front() >= previous_source);   // 页序=输入帧序（同帧可多页）
        previous_source = page.sources.front();
    }
}
