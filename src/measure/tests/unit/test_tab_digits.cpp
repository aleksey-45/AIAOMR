// M3-TAB：TAB 数字块扫描 + 0-9 分类 + 弦号/两位数/括号/滑线 + dump overlay + config 消费。
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../../internal.hpp"
#include "../../tab/tab_digits.hpp"
#include "../../tab/tab_glyph_templates.hpp"
#include "../../tab/tab_glyphs.hpp"
#include "../synthetic_page.hpp"
#include "../test_helpers.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::measure::detail;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;
namespace fs = std::filesystem;

namespace {

test::CropSpec digits_spec() {
    test::CropSpec spec;
    spec.width = 1100;
    spec.height = 300;
    spec.deg = 18.0f;
    spec.staff_gap_px = 20;
    spec.tab_top_gap_px = 32;
    // 21px 字高（0.78 x 弦距）：再小的最近邻采样会让旧模板 0 的中孔失真，不代表真实页。
    spec.tab_gap_px = 27;
    spec.strings = 4;
    return spec;
}

detail::TabScan scan_of(const skeleton::MeasureCrop& crop,
                        const measure::ReadOptions& options = measure::ReadOptions{},
                        bool video_scale = false) {
    measure::MeasureContext context;
    context.strings = static_cast<int>(crop.tab_lines.size());
    context.video_scale = video_scale;
    return detail::scan_tab_digits(crop.image, crop.tab_lines, context, options);
}

std::vector<const detail::TabBlock*> readable_blocks(const detail::TabScan& scan) {
    std::vector<const detail::TabBlock*> blocks;
    for (const detail::TabBlock& block : scan.blocks) {
        if (block.readable) {
            blocks.push_back(&block);
        }
    }
    return blocks;
}

// 合成一个纯数字裁片：所有数字画在同一条弦上，x 递增。
std::vector<common::Image> draw_digit_samples() {
    std::vector<common::Image> images;
    for (int digit = 0; digit <= 9; ++digit) {
        common::Image image = test::make_rgb(40, 60);
        detail::draw_digit_glyph(image, 12, 18, 24, digit);
        images.push_back(std::move(image));
    }
    return images;
}

}  // namespace

TEST_CASE("tab_glyphs: 0-9 模板字形可分类，空白/双闸拒收", "[measure][tab_glyphs]") {
    detail::GlyphClassifier classifier(16, 24);
    // 直接用旧模板位图（16x24 二值）作为掩码：分类器包含旧模板变体，应全部分对。
    for (int digit = 0; digit <= 9; ++digit) {
        const auto& bitmap = detail::old_digit_bitmap(digit);
        const std::vector<uint8_t> mask(bitmap.begin(), bitmap.end());
        const detail::GlyphMatch match = classifier.classify(mask, 16, 24, 0.75, 0.05);
        CHECK(match.digit == digit);
        CHECK(match.accepted);
        CHECK(match.score >= 0.75);
        // 双闸：margin 闸放到 1.1（不可达）时必须拒收。
        const detail::GlyphMatch strict = classifier.classify(mask, 16, 24, 0.75, 1.1);
        CHECK_FALSE(strict.accepted);
    }
    const std::vector<uint8_t> blank(16 * 24, 0);
    CHECK_FALSE(classifier.classify(blank, 16, 24, 0.75, 0.05).accepted);
    // 非默认画布尺寸也应按 config 生效，不崩溃、仍能分对 0-9 模板里的 1。
    detail::GlyphClassifier small(12, 20);
    const auto& one = detail::old_digit_bitmap(1);
    const std::vector<uint8_t> mask(one.begin(), one.end());
    CHECK(small.classify(mask, 16, 24, 0.50, 0.0).accepted);
}

TEST_CASE("tab_digits: 合成 0-9 单字形全部读对且弦号/品数正确", "[measure][tab_digits]") {
    test::CropSpec spec = digits_spec();
    for (int digit = 0; digit <= 9; ++digit) {
        spec.frets.push_back(test::FretSpec{1, 80 + digit * 90, digit, false});
    }
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const detail::TabScan scan = scan_of(crop);
    const std::vector<const detail::TabBlock*> blocks = readable_blocks(scan);
    REQUIRE(blocks.size() == 10);
    for (int digit = 0; digit <= 9; ++digit) {
        INFO("digit=" << digit);
        CHECK(blocks[static_cast<std::size_t>(digit)]->value == digit);
        CHECK(blocks[static_cast<std::size_t>(digit)]->string == 1);
        CHECK(blocks[static_cast<std::size_t>(digit)]->tied == false);
        CHECK(blocks[static_cast<std::size_t>(digit)]->reason.empty());
        CHECK(blocks[static_cast<std::size_t>(digit)]->confidence >= 0.75);
        CHECK(blocks[static_cast<std::size_t>(digit)]->glyph_boxes.size() == 1);
    }
    CHECK(scan.reason.empty());
    CHECK(scan.spacing == Catch::Approx(27.0));
}

TEST_CASE("tab_digits: 两位数合并成一块，括号 tie 剥离并标记", "[measure][tab_digits]") {
    test::CropSpec spec = digits_spec();
    spec.frets = {
        test::FretSpec{1, 120, 12, false},
        test::FretSpec{1, 320, 3, true},
        test::FretSpec{1, 520, 10, false},
    };
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const detail::TabScan scan = scan_of(crop);
    const std::vector<const detail::TabBlock*> blocks = readable_blocks(scan);
    REQUIRE(blocks.size() == 3);
    CHECK(blocks[0]->value == 12);
    CHECK(blocks[0]->glyph_boxes.size() == 2);
    CHECK_FALSE(blocks[0]->tied);
    CHECK(blocks[1]->value == 3);
    CHECK(blocks[1]->tied);
    CHECK(blocks[1]->glyph_boxes.size() == 1);  // 括号不计入字形数
    CHECK(blocks[2]->value == 10);
    CHECK(blocks[2]->glyph_boxes.size() == 2);
}

TEST_CASE("tab_digits: 滑弦斜线按同弦中位高剔除，不产块", "[measure][tab_digits]") {
    test::CropSpec spec = digits_spec();
    // 同弦数字足够多，中位高 = 数字高（真实谱里滑线远少于数字）。
    spec.frets = {
        test::FretSpec{1, 120, 5, false},
        test::FretSpec{1, 260, 6, false},
        test::FretSpec{1, 400, 3, false},
    };
    spec.slides = {test::SlideSpec{1, 620}, test::SlideSpec{1, 780}};
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const detail::TabScan scan = scan_of(crop);
    const std::vector<const detail::TabBlock*> blocks = readable_blocks(scan);
    REQUIRE(blocks.size() == 3);
    CHECK(blocks[0]->value == 5);
    CHECK(scan.blocks.size() == 3);
}

TEST_CASE("tab_digits: 同 onset 多弦 = 多个块，弦号按 GP5（1=最低音弦）", "[measure][tab_digits]") {
    test::CropSpec spec = digits_spec();
    spec.frets = {
        test::FretSpec{1, 200, 3, false},
        test::FretSpec{2, 200, 5, false},
        test::FretSpec{3, 200, 7, false},
    };
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const detail::TabScan scan = scan_of(crop);
    REQUIRE(scan.blocks.size() == 3);
    std::vector<int> strings;
    std::vector<int> values;
    for (const detail::TabBlock& block : scan.blocks) {
        REQUIRE(block.readable);
        strings.push_back(block.string);
        values.push_back(block.value);
    }
    std::sort(strings.begin(), strings.end());
    CHECK(strings == std::vector<int>{1, 2, 3});
    CHECK(values == std::vector<int>{3, 5, 7});  // 同 x 时按 string 升序：s1=3、s2=5、s3=7
    // 最高弦（string=4）在最上面那根线（tab_line_index=0）。
    test::CropSpec top_spec = digits_spec();
    top_spec.frets = {test::FretSpec{4, 150, 9, false}};
    const detail::TabScan top_scan = scan_of(test::make_measure_crop(top_spec));
    REQUIRE(top_scan.blocks.size() == 1);
    CHECK(top_scan.blocks.front().string == 4);
    CHECK(top_scan.blocks.front().tab_line_index == 0);
}

TEST_CASE("tab_digits: 只有弦线/竖小节线/空白不产块", "[measure][tab_digits]") {
    // 只有弦线
    const skeleton::MeasureCrop lines_only = test::make_measure_crop(digits_spec());
    CHECK(scan_of(lines_only).blocks.empty());
    // 竖小节线（2px 宽、贯穿带）和小节线状粗线都不该被当数字
    test::CropSpec spec = digits_spec();
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    common::Image image = crop.image;
    const int band_top = static_cast<int>(std::lround(crop.tab_lines.front())) - 5;
    const int band_bottom = static_cast<int>(std::lround(crop.tab_lines.back())) + 5;
    test::fill_rect(image, 400, band_top, 2, band_bottom - band_top, 0);
    test::fill_rect(image, 900, band_top, 12, band_bottom - band_top, 0);
    skeleton::MeasureCrop with_barline = crop;
    with_barline.image = std::move(image);
    CHECK(scan_of(with_barline).blocks.empty());
    // 空白裁片：扫描层给原因，不产块
    skeleton::MeasureCrop blank = crop;
    blank.image = test::make_rgb(200, 120);
    const detail::TabScan blank_scan = scan_of(blank);
    CHECK(blank_scan.blocks.empty());
    CHECK(blank_scan.reason == "blank_crop");
}

TEST_CASE("tab_digits: 块中心离弦线过远 -> string_unknown 原因码（不猜弦号）",
          "[measure][tab_digits]") {
    test::CropSpec spec = digits_spec();
    const skeleton::MeasureCrop base = test::make_measure_crop(spec);
    common::Image image = base.image;
    const int line0 = static_cast<int>(std::lround(base.tab_lines.front()));
    const int height = std::max(4, static_cast<int>(std::lround(0.78 * spec.tab_gap_px)));
    detail::draw_digit_glyph(image, 220,
                             line0 - static_cast<int>(std::lround(0.7 * spec.tab_gap_px)) -
                                 height / 2,
                             height, 5);
    skeleton::MeasureCrop crop = base;
    crop.image = std::move(image);
    measure::ReadOptions options;
    options.thresholds.tab_digits.band_pad_deg = 1.0;
    const detail::TabScan scan = scan_of(crop, options);
    REQUIRE(scan.blocks.size() == 1);
    CHECK_FALSE(scan.blocks.front().readable);
    CHECK(scan.blocks.front().reason == "string_unknown");
    CHECK(scan.blocks.front().string == 0);
}

TEST_CASE("tab_digits: 同弦超过 max_glyphs 个字形 -> too_many_glyphs 原因码",
          "[measure][tab_digits]") {
    test::CropSpec spec = digits_spec();
    const int glyph_width = std::max(1, (16 * 21 + 12) / 24);
    spec.frets = {
        test::FretSpec{1, 200, 5, false},
        test::FretSpec{1, 200 + glyph_width + 2, 6, false},
        test::FretSpec{1, 200 + 2 * (glyph_width + 2), 3, false},
    };
    const detail::TabScan scan = scan_of(test::make_measure_crop(spec));
    REQUIRE(scan.blocks.size() == 1);
    CHECK_FALSE(scan.blocks.front().readable);
    CHECK(scan.blocks.front().reason == "too_many_glyphs");
    CHECK(scan.blocks.front().glyph_boxes.size() == 3);
}

TEST_CASE("tab_digits: read_measure 接线 columns（和弦/列序）与 evidence（tab_digit/tab_tie）",
          "[measure][tab_digits][api]") {
    test::CropSpec spec = digits_spec();
    spec.frets = {
        test::FretSpec{1, 150, 5, false},
        test::FretSpec{2, 400, 3, true},
    };
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const auto result = measure::read_measure(crop, test::make_context(spec),
                                              measure::ReadOptions{});
    REQUIRE(result.ok());
    const measure::MeasureData& data = result.value();
    CHECK_FALSE(data.abstain.has_value());
    REQUIRE(data.columns.size() == 2);
    CHECK(data.columns[0].x_ratio < data.columns[1].x_ratio);
    REQUIRE(data.columns[0].notes.size() == 1);
    CHECK(data.columns[0].notes[0].string == 1);
    CHECK(data.columns[0].notes[0].fret == 5);
    REQUIRE(data.columns[1].notes.size() == 1);
    CHECK(data.columns[1].notes[0].tied);
    REQUIRE(data.evidence.size() == 2);
    bool saw_tied = false;
    for (const measure::Evidence& evidence : data.evidence) {
        CHECK((evidence.kind == "tab_digit" || evidence.kind == "tab_tie"));
        CHECK(evidence.box.width > 0);
        CHECK(evidence.confidence >= 0.75);
        saw_tied = saw_tied || evidence.kind == "tab_tie";
    }
    CHECK(saw_tied);
}

TEST_CASE("tab_digits: dump overlay 画出块框与读数字符，且两跑一致", "[measure][tab_digits][dump]") {
    test::CropSpec spec = digits_spec();
    spec.frets = {
        test::FretSpec{1, 160, 6, false},
        test::FretSpec{2, 400, 3, true},
    };
    std::vector<skeleton::MeasureCrop> crops{test::make_measure_crop(spec)};
    const measure::MeasureResult result = test::read_all(crops);
    const fs::path dir = test::make_temp_dir("tab_digits_overlay");
    const common::DumpOptions options{dir, true, true};
    measure::dump(result, options);
    const auto overlay = common::decode_image(dir / "measure_001.overlay.png");
    REQUIRE(overlay.ok());
    REQUIRE_FALSE(result.measures[0].evidence.empty());
    // 证据框边框像素被染成对应颜色（tab_digit 橙 #F28C28 / tab_tie 青 #00ACC1）。
    for (const measure::Evidence& evidence : result.measures[0].evidence) {
        const uint8_t* pixel = overlay.value().pixel(evidence.box.x, evidence.box.y);
        const bool orange = pixel[0] == 0xF2 && pixel[1] == 0x8C && pixel[2] == 0x28;
        const bool cyan = pixel[0] == 0x00 && pixel[1] == 0xAC && pixel[2] == 0xC1;
        if (evidence.kind == "tab_digit") {
            CHECK(orange);
        } else {
            CHECK(cyan);
        }
    }
    // 两跑逐字节一致（覆盖 draw 顺序/字体/Label 位置都确定）。
    const auto first = test::read_file_bytes(dir / "measure_001.overlay.png");
    measure::dump(result, options);
    CHECK(test::read_file_bytes(dir / "measure_001.overlay.png") == first);
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("tab_digits: config 阈值确有消费者（尺寸带/分类双闸改变结果）",
          "[measure][tab_digits][config]") {
    test::CropSpec spec = digits_spec();
    spec.frets = {test::FretSpec{1, 200, 5, false}};
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    // 尺寸带收紧到 0.4deg：0.78deg 高的数字不再是候选 -> 无证据。
    measure::ReadOptions tight;
    tight.thresholds.tab_digits.block_height_max_deg = 0.4;
    CHECK(scan_of(crop, tight).blocks.empty());
    // 分类下限抬到不可达：块仍在，但整块判不准（原因码而不是猜）。
    measure::ReadOptions strict;
    strict.thresholds.glyphs.accept_min = 1.1;
    const detail::TabScan strict_scan = scan_of(crop, strict);
    REQUIRE(strict_scan.blocks.size() == 1);
    CHECK_FALSE(strict_scan.blocks.front().readable);
    CHECK(strict_scan.blocks.front().reason == "glyph_unreadable");
    // 合并间隙收紧到 0：两位数被拆成两块（每块 1 字形）。
    test::CropSpec two = digits_spec();
    two.frets = {test::FretSpec{1, 200, 12, false}};
    const skeleton::MeasureCrop two_crop = test::make_measure_crop(two);
    measure::ReadOptions no_merge;
    no_merge.thresholds.tab_digits.glyph_gap_deg = 0.0;
    const detail::TabScan split = scan_of(two_crop, no_merge);
    REQUIRE(split.blocks.size() == 2);
    CHECK(split.blocks[0].value == 1);
    CHECK(split.blocks[1].value == 2);
}

TEST_CASE("tab_glyphs: video_scale 模板库仍能读旧二值模板字形（P 路径不回归）",
          "[measure][tab_glyphs][video]") {
    detail::GlyphClassifier video(16, 24, true);
    for (int digit = 0; digit <= 9; ++digit) {
        const auto& bitmap = detail::old_digit_bitmap(digit);
        const std::vector<uint8_t> mask(bitmap.begin(), bitmap.end());
        const detail::GlyphMatch match = video.classify(mask, 16, 24, 0.75, 0.05);
        CHECK(match.digit == digit);
        CHECK(match.accepted);
    }
}

TEST_CASE("tab_digits: video_scale 真正生效（V 字号带收窄 + V 括号带不把数字当括号）",
          "[measure][tab_digits][video]") {
    // 1) 0.19x0.48 弦距的细碎墨块：P 带内是候选（报 glyph_unreadable），V 带内直接不是候选。
    test::CropSpec spec = digits_spec();
    skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const int line_y = static_cast<int>(std::lround(crop.tab_lines[2]));
    const int fragment_width = 6;    // 0.22 x 27 弦距
    const int fragment_height = 13;  // 0.48 x 27 弦距
    const int fragment_left = 150;
    test::erase_line_run(crop.image, line_y, fragment_left - 2,
                         fragment_left + fragment_width + 2);
    test::fill_rect(crop.image, fragment_left, line_y - fragment_height / 2, fragment_width,
                    fragment_height, 0);
    CHECK_FALSE(scan_of(crop, measure::ReadOptions{}, false).blocks.empty());
    CHECK(scan_of(crop, measure::ReadOptions{}, true).blocks.empty());

    // 2) 细高竖条（0.22x0.96 弦距）：P 括号带（高≥0.85、宽≤0.35）和 V 括号带
    //    （高≥0.80、宽≤0.32）都会把它当括号剥掉 -> tied（V 原来 1.02 下界会漏掉 yuai/stay 的括号）。
    test::CropSpec tie_spec = digits_spec();
    tie_spec.frets = {test::FretSpec{2, 220, 6, false}};
    skeleton::MeasureCrop tie_crop = test::make_measure_crop(tie_spec);
    const int tie_line = static_cast<int>(std::lround(tie_crop.tab_lines[2]));
    const int bar_width = 6;
    const int bar_height = 26;  // 0.96 x 27 弦距
    const int bar_left = 205;   // 与数字的间隙 ≤ glyph_gap（0.35 弦距）
    test::erase_line_run(tie_crop.image, tie_line, bar_left - 2, bar_left + bar_width + 2);
    test::fill_rect(tie_crop.image, bar_left, tie_line - bar_height / 2, bar_width, bar_height,
                    0);
    const detail::TabScan p_scan = scan_of(tie_crop, measure::ReadOptions{}, false);
    REQUIRE(p_scan.blocks.size() == 1);
    CHECK(p_scan.blocks.front().tied);
    CHECK(p_scan.blocks.front().value == 6);
    const detail::TabScan v_scan = scan_of(tie_crop, measure::ReadOptions{}, true);
    REQUIRE(v_scan.blocks.size() == 1);
    CHECK(v_scan.blocks.front().tied);
    CHECK(v_scan.blocks.front().value == 6);
}


TEST_CASE("measure: SVG 冷启动字形模板覆盖 0-9 且格式合法", "[measure][tab][templates]") {
    std::array<bool, 10> base_seen{};
    for (const detail::SoftTemplateHex& item : detail::svg_soft_digit_hex()) {
        REQUIRE(item.digit >= 0);
        REQUIRE(item.digit <= 9);
        base_seen[static_cast<std::size_t>(item.digit)] = true;
        CHECK(item.hex.size() == 16u * 24u * 2u);
    }
    for (std::size_t digit = 0; digit < base_seen.size(); ++digit) {
        CAPTURE(digit);
        CHECK(base_seen[digit]);
    }
    std::array<bool, 10> thin_seen{};
    for (const detail::SoftTemplateHex& item : detail::svg_thin_digit_hex()) {
        REQUIRE(item.digit >= 0);
        REQUIRE(item.digit <= 9);
        thin_seen[static_cast<std::size_t>(item.digit)] = true;
        CHECK(item.hex.size() == 16u * 24u * 2u);
    }
    for (std::size_t digit = 0; digit < thin_seen.size(); ++digit) {
        CAPTURE(digit);
        CHECK(thin_seen[digit]);
    }
    for (const detail::SoftTemplateHex& item : detail::svg_mute_digit_hex()) {
        CHECK(item.digit == detail::kMuteLabel);
        CHECK(item.hex.size() == 16u * 24u * 2u);
    }
    for (const detail::SoftTemplateHex& item : detail::svg_mute_thin_digit_hex()) {
        CHECK(item.digit == detail::kMuteLabel);
        CHECK(item.hex.size() == 16u * 24u * 2u);
    }
}

TEST_CASE("measure: 闷音 X 单块识别为 mute、不猜品位", "[measure][tab][mute]") {
    test::CropSpec spec = digits_spec();
    const int line_y = test::tab_line_of(spec, 1);
    const int center_x = 260;
    skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    // X：两条对角笔画（高/宽约 0.9 弦距，比品数字更宽更高）；谱线在 X 处断开。
    const int half = 11;
    test::erase_line_run(crop.image, line_y, center_x - half - 2, center_x + half + 2);
    for (int step = -half; step <= half; ++step) {
        test::fill_rect(crop.image, center_x + step, line_y + step, 2, 2, 0);
        test::fill_rect(crop.image, center_x + step, line_y - step, 2, 2, 0);
    }
    const detail::TabScan scan = scan_of(crop);
    const std::vector<const detail::TabBlock*> blocks = readable_blocks(scan);
    REQUIRE(blocks.size() == 1);
    CHECK(blocks.front()->mute);
    CHECK(blocks.front()->value == 0);
    CHECK(blocks.front()->string == 1);
    CHECK_FALSE(blocks.front()->tied);
}
