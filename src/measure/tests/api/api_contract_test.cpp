// M3-TAB：measure API 契约测试（TAB-only：列/和弦/顺序/tied/原因码/确定性/非法输入）。
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../synthetic_page.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;

namespace {

skeleton::MeasureCrop crop_with(std::vector<test::FretSpec> frets) {
    test::CropSpec spec;
    spec.width = 520;
    spec.height = 220;
    spec.frets = std::move(frets);
    return test::make_measure_crop(spec);
}

measure::ReadOptions options_for(const test::CropSpec& spec = test::CropSpec{}) {
    (void)spec;
    return measure::ReadOptions{};
}

void require_failed_with_measure_code(const common::Result<measure::MeasureData>& result) {
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kMeasureFailed);
    CHECK(std::string(common::error_code_name(result.error().code)) == "E_MEASURE_FAILED");
    CHECK(result.error().message.rfind("measure: ", 0) == 0);
}

}  // namespace

TEST_CASE("measure api: 和弦同列 + 两列按 x 升序 + x_ratio 归一化", "[measure][api]") {
    // 第 1 列：弦 1 品 3 与弦 2 品 2（同 x 和弦）；第 2 列：弦 1 品 5。
    // 注：合成 9x14 的品数 "0" 与 "8" 模板 margin 不足（真实页的 0 可读，见 yuai/stay 统计）；
    // 本用例只验证列分组，避免用 0 把字形匹配问题混进来。
    const skeleton::MeasureCrop crop =
        crop_with({test::FretSpec{1, 140, 3, false}, test::FretSpec{2, 141, 2, false},
                   test::FretSpec{1, 320, 5, false}});
    const measure::MeasureContext context = test::make_context(test::CropSpec{});
    const auto result = measure::read_measure(crop, context, options_for());
    REQUIRE(result.ok());
    const auto& data = result.value();
    CHECK(data.index == 1);
    CHECK_FALSE(data.abstain.has_value());
    REQUIRE(data.columns.size() == 2);
    CHECK(data.columns[0].x_ratio < data.columns[1].x_ratio);
    CHECK(data.columns[0].x_ratio > 0.0f);
    CHECK(data.columns[0].x_ratio < 1.0f);
    REQUIRE(data.columns[0].notes.size() == 2);
    CHECK(data.columns[0].notes[0].string == 1);
    CHECK(data.columns[0].notes[0].fret == 3);
    CHECK(data.columns[0].notes[1].string == 2);
    CHECK(data.columns[0].notes[1].fret == 2);
    REQUIRE(data.columns[1].notes.size() == 1);
    CHECK(data.columns[1].notes[0].fret == 5);
    CHECK(data.columns[0].confidence >= 0.75);
    // x_ratio 合理性：第 1 列在裁片左半、第 2 列在右半。
    CHECK(data.columns[0].x_ratio < 0.5f);
    CHECK(data.columns[1].x_ratio > 0.5f);
}

TEST_CASE("measure api: 括号 tie 标 tied 且仍进本列；mute 未知恒 false", "[measure][api]") {
    const skeleton::MeasureCrop crop =
        crop_with({test::FretSpec{2, 200, 3, true}, test::FretSpec{1, 360, 7, false}});
    const auto result =
        measure::read_measure(crop, test::make_context(test::CropSpec{}), options_for());
    REQUIRE(result.ok());
    REQUIRE(result.value().columns.size() == 2);
    const measure::TabNote& tied_note = result.value().columns[0].notes[0];
    CHECK(tied_note.tied);
    CHECK_FALSE(tied_note.mute);   // P/合成语料无 `x` 闷音样本：未知不猜，恒 false
    // 证据 label 用「弦字母:品」：G/D/A/E 对应 4/3/2/1 弦（如 "G:3"、"tie D:7"）。
    bool saw_tie = false;
    for (const measure::Evidence& evidence : result.value().evidence) {
        CHECK((evidence.kind == "tab_digit" || evidence.kind == "tab_tie"));
        if (evidence.kind == "tab_tie") {
            CHECK(evidence.label.rfind("tie ", 0) == 0);
            saw_tie = true;
        }
    }
    CHECK(saw_tie);
    bool saw_digit_label = false;
    for (const measure::Evidence& evidence : result.value().evidence) {
        if (evidence.kind == "tab_digit") {
            const std::size_t colon = evidence.label.find(':');
            REQUIRE(colon != std::string::npos);
            const std::string string_name = evidence.label.substr(0, colon);
            CHECK((string_name == "G" || string_name == "D" || string_name == "A" ||
                   string_name == "E"));
            CHECK(std::all_of(evidence.label.begin() + static_cast<std::ptrdiff_t>(colon) + 1,
                              evidence.label.end(),
                              [](char value) { return value >= '0' && value <= '9'; }));
            saw_digit_label = true;
        }
    }
    CHECK(saw_digit_label);
}

TEST_CASE("measure api: 只有弦线的休止格 -> 空 columns 且不 abstain", "[measure][api]") {
    const skeleton::MeasureCrop crop = test::make_measure_crop(test::CropSpec{});
    const auto result =
        measure::read_measure(crop, test::make_context(test::CropSpec{}), options_for());
    REQUIRE(result.ok());
    CHECK(result.value().columns.empty());
    CHECK(result.value().evidence.empty());
    CHECK_FALSE(result.value().abstain.has_value());   // 空列 = 正常休止格，不是弃权
}

TEST_CASE("measure api: 空白图 -> abstain（原因码 + warning），不是失败", "[measure][api]") {
    test::CropSpec spec;
    skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    crop.image = test::make_rgb(spec.width, spec.height);   // 全白：只剩 TAB 线位
    const auto result = measure::read_measure(crop, test::make_context(spec), options_for());
    REQUIRE(result.ok());
    REQUIRE(result.value().abstain.has_value());
    CHECK(result.value().abstain->reason == "blank_crop");
    REQUIRE_FALSE(result.value().warnings.empty());
    CHECK(result.value().warnings.front().code == "tab_scan_unavailable");
    CHECK(result.value().columns.empty());
}

TEST_CASE("measure api: 空图/坏通道/坏 deg/坏上下文 -> E_MEASURE_FAILED", "[measure][api]") {
    const measure::ReadOptions options;
    const measure::MeasureContext context = test::make_context(test::CropSpec{});
    SECTION("空图") {
        skeleton::MeasureCrop crop = test::make_measure_crop(test::CropSpec{});
        crop.image = common::Image{};
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("非法通道") {
        skeleton::MeasureCrop crop = test::make_measure_crop(test::CropSpec{});
        crop.image.channels = 2;
        crop.image.pixels.assign(static_cast<std::size_t>(crop.image.width) *
                                     static_cast<std::size_t>(crop.image.height) * 2,
                                 0);
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("crop.deg=0") {
        skeleton::MeasureCrop crop = test::make_measure_crop(test::CropSpec{});
        crop.deg = 0.0f;
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("context.strings=0") {
        measure::MeasureContext bad = context;
        bad.strings = 0;
        require_failed_with_measure_code(
            measure::read_measure(test::make_measure_crop(test::CropSpec{}), bad, options));
    }
}

TEST_CASE("measure api: TAB 线位非法 -> E_MEASURE_FAILED", "[measure][api]") {
    const measure::ReadOptions options;
    const measure::MeasureContext context = test::make_context(test::CropSpec{});
    SECTION("缺 tab_lines") {
        skeleton::MeasureCrop crop = test::make_measure_crop(test::CropSpec{});
        crop.tab_lines.clear();
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("非单调") {
        skeleton::MeasureCrop crop = test::make_measure_crop(test::CropSpec{});
        std::swap(crop.tab_lines[0], crop.tab_lines[1]);
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("越界") {
        skeleton::MeasureCrop crop = test::make_measure_crop(test::CropSpec{});
        crop.tab_lines.front() = -100.0f;
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
    SECTION("NaN") {
        skeleton::MeasureCrop crop = test::make_measure_crop(test::CropSpec{});
        crop.tab_lines.front() = std::numeric_limits<float>::quiet_NaN();
        require_failed_with_measure_code(measure::read_measure(crop, context, options));
    }
}

TEST_CASE("measure api: 弦数与 tab_lines 不匹配 -> abstain 而不是错误", "[measure][api]") {
    measure::MeasureContext context = test::make_context(test::CropSpec{});
    context.strings = 2;   // 合成裁片画了 4 根 TAB 弦
    const auto result =
        measure::read_measure(test::make_measure_crop(test::CropSpec{}), context,
                              measure::ReadOptions{});
    REQUIRE(result.ok());
    REQUIRE(result.value().abstain.has_value());
    CHECK(result.value().abstain->reason == "tab_strings_mismatch");
    CHECK(result.value().columns.empty());
}

TEST_CASE("measure api: 同列同弦重复 -> 只留一个音 + duplicate_string 证据", "[measure][api]") {
    // 放宽同列间隙到 2 弦距：同弦两个相距 ~20px 的块会进同一列。
    test::CropSpec spec;
    spec.width = 520;
    spec.frets = {test::FretSpec{1, 160, 3, false}, test::FretSpec{1, 180, 5, false}};
    measure::ReadOptions relaxed;
    relaxed.thresholds.columns.chord_gap_deg = 2.0;
    const auto result = measure::read_measure(test::make_measure_crop(spec),
                                              test::make_context(spec), relaxed);
    REQUIRE(result.ok());
    REQUIRE(result.value().columns.size() == 1);
    CHECK(result.value().columns[0].notes.size() == 1);   // 重复弦只留先出现者
    bool saw_duplicate = false;
    for (const measure::Evidence& evidence : result.value().evidence) {
        if (evidence.kind == "duplicate_string") {
            saw_duplicate = true;
            CHECK(evidence.label == "abstain duplicate_string");
        }
    }
    CHECK(saw_duplicate);
}

TEST_CASE("measure api: enable_ai_review=true 记 warning，不影响 TAB 读取", "[measure][api]") {
    measure::ReadOptions options;
    options.enable_ai_review = true;
    test::CropSpec spec;
    spec.frets = {test::FretSpec{1, 200, 9, false}};
    const auto result =
        measure::read_measure(test::make_measure_crop(spec), test::make_context(spec), options);
    REQUIRE(result.ok());
    REQUIRE(result.value().warnings.size() == 1);
    CHECK(result.value().warnings.front().code == "ai_review_unsupported");
    CHECK_FALSE(result.value().columns.empty());
}

TEST_CASE("measure api: 同输入两次 to_json 一致；证据框在裁片内", "[measure][api]") {
    test::CropSpec spec;
    spec.width = 520;
    spec.frets = {test::FretSpec{1, 140, 12, false}, test::FretSpec{3, 300, 7, true}};
    const skeleton::MeasureCrop crop = test::make_measure_crop(spec);
    const measure::MeasureContext context = test::make_context(spec);
    const auto first = measure::read_measure(crop, context, measure::ReadOptions{});
    const auto second = measure::read_measure(crop, context, measure::ReadOptions{});
    REQUIRE(first.ok());
    REQUIRE(second.ok());
    CHECK(common::write_json_string(measure::to_json(first.value())) ==
          common::write_json_string(measure::to_json(second.value())));
    for (const measure::Evidence& evidence : first.value().evidence) {
        CHECK(evidence.box.x >= 0);
        CHECK(evidence.box.y >= 0);
        CHECK(evidence.box.x1() <= crop.image.width);
        CHECK(evidence.box.y1() <= crop.image.height);
        CHECK_FALSE(evidence.label.empty());
    }
}
