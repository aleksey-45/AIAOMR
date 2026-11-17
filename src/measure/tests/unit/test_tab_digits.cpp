// M3b：TAB 数字块扫描 + 0-9 分类 + 弦号/两位数/括号/滑线 + dump overlay + config 消费。
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../../internal.hpp"
#include "../../tab_digits.hpp"
#include "../../tab_glyphs.hpp"
#include "../synthetic_page.hpp"
#include "../test_helpers.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace detail = aiaomr::measure::detail;
namespace measure = aiaomr::measure;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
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
                        const measure::ReadOptions& options = measure::ReadOptions{}) {
    measure::MeasureContext context;
    context.strings = static_cast<int>(crop.tab_lines.size());
    context.ticks_per_beat = 480;
    context.beats_per_measure = 4;
    context.video_scale = false;
    context.deg = crop.deg;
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

std::optional<std::string> env_path(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return std::nullopt;
    }
    return std::string(value);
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

TEST_CASE("tab_digits: read_measure 接线 evidence（tab_digit/tab_tie）且仍弃权节奏",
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
    CHECK(data.beats.empty());
    REQUIRE(data.abstain.has_value());
    CHECK(data.abstain->reason == "rhythm_not_implemented");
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

// 真实 assessment 诊断：env 未设时跳过（测试默认离线、不依赖 assessment 图片）。
TEST_CASE("tab_digits: assessment P 三曲真实裁片块统计（env 保护）",
          "[measure][tab_digits][diagnostic]") {
    const auto assessment = env_path("AIAOMR_ASSESSMENT_DIR");
    if (!assessment) {
        SUCCEED("AIAOMR_ASSESSMENT_DIR 未设置，跳过真实页诊断");
        return;
    }
    const fs::path root(*assessment);
    const fs::path out = test::make_temp_dir("tab_digits_assessment");
    common::Json summary;
    summary["schema_version"] = 1;
    summary["layer"] = "measure";
    common::Json units = common::Json::array();
    for (const std::string unit : {"kletka", "night_dancer", "old_man_and_sea"}) {
        const fs::path images_dir = root / "P" / unit / "images";
        REQUIRE(fs::is_directory(images_dir));
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(images_dir)) {
            if (entry.is_regular_file()) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());
        std::vector<common::Image> images;
        for (const fs::path& file : files) {
            auto decoded = common::decode_image(file);
            REQUIRE(decoded.ok());
            images.push_back(decoded.take());
        }
        recognition::ImageProfile profile;
        profile.cls = recognition::InputClass::kP;
        purify::PurifyOptions purify_options;
        purify_options.max_side_px = 8192;
        purify_options.enable_denoise = false;
        purify_options.min_deskew_deg = 2.0;
        for (const fs::path& file : files) {
            purify_options.source_ids.push_back(file.filename().string());
        }
        const auto purified = purify::purify(
            std::span<const common::Image>(images.data(), images.size()), profile, purify_options);
        REQUIRE(purified.ok());
        skeleton::SkeletonOptions skeleton_options;
        const auto skeleton_result = skeleton::build_skeleton(purified.value(), skeleton_options);
        REQUIRE(skeleton_result.ok());
        const skeleton::SkeletonResult& skeleton = skeleton_result.value();

        int cells = 0;
        int readable_blocks = 0;
        int total_blocks = 0;
        std::map<std::string, int> reasons;
        int tied_blocks = 0;
        common::Json cells_json = common::Json::array();
        for (const skeleton::MeasureCrop& crop : skeleton.measures) {
            measure::MeasureContext context;
            context.strings = skeleton.meta.string_count;
            context.ticks_per_beat = 480;
            context.beats_per_measure = 4;
            context.video_scale = false;
            context.deg = crop.deg;
            const auto data = measure::read_measure(crop, context, measure::ReadOptions{});
            REQUIRE(data.ok());
            ++cells;
            common::Json cell;
            cell["index"] = crop.index;
            cell["blocks"] = 0;
            cell["readable"] = 0;
            cell["tied"] = 0;
            common::Json cell_reasons = common::Json::array();
            for (const measure::Evidence& evidence : data.value().evidence) {
                ++total_blocks;
                if (evidence.kind == "tab_digit" || evidence.kind == "tab_tie") {
                    ++readable_blocks;
                    if (evidence.kind == "tab_tie") {
                        ++tied_blocks;
                    }
                } else {
                    ++reasons[evidence.kind];
                    cell_reasons.push_back(evidence.kind);
                }
            }
            cell["blocks"] = static_cast<int>(data.value().evidence.size());
            cell["readable"] = static_cast<int>(std::count_if(
                data.value().evidence.begin(), data.value().evidence.end(),
                [](const measure::Evidence& evidence) {
                    return evidence.kind == "tab_digit" || evidence.kind == "tab_tie";
                }));
            cell["tied"] = static_cast<int>(std::count_if(
                data.value().evidence.begin(), data.value().evidence.end(),
                [](const measure::Evidence& evidence) { return evidence.kind == "tab_tie"; }));
            cell["reasons"] = std::move(cell_reasons);
            cells_json.push_back(std::move(cell));
        }
        common::Json reasons_json = common::Json::object();
        for (const auto& [reason, count] : reasons) {
            reasons_json[reason] = count;
        }
        common::Json unit_json;
        unit_json["unit"] = unit;
        unit_json["pages"] = static_cast<int>(files.size());
        unit_json["cells"] = cells;
        unit_json["total_blocks"] = total_blocks;
        unit_json["readable_blocks"] = readable_blocks;
        unit_json["tied_blocks"] = tied_blocks;
        unit_json["reasons"] = std::move(reasons_json);
        unit_json["cells_per_measure"] = std::move(cells_json);
        units.push_back(std::move(unit_json));
        CHECK(total_blocks >= readable_blocks);
    }
    summary["units"] = std::move(units);
    std::ofstream stream(out / "tab_digits_assessment.json", std::ios::binary);
    REQUIRE(stream.good());
    stream << common::write_json_string(summary) << "\n";
    stream.close();
    CHECK(fs::is_regular_file(out / "tab_digits_assessment.json"));
}

