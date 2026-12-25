// A1 阻塞二：detect-systems 几何下 staff_gallery bar 6/9 的高音八分音符符尾湾
// （符干 + 符尾围出的竖长白隙）曾被空心模板收成二分符头：每格多 2 个 hollow，
// 且 bar 6 第 4 beat 所在符干的首符头变 hollow，writers 按时值读成 half。
// 这里用真实页走 purify(detect_systems=true) → build_skeleton → read_staff_symbols，
// 锁住“bar 6/9 各 4 个实心符头、符干与符头 1:1、真实空心不丢”的 measure 侧契约。
#include <cstddef>
#include <filesystem>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;
namespace test = aiaomr::measure::test;

namespace {

const skeleton::MeasureCrop* find_crop(const skeleton::SkeletonResult& result, int index) {
    for (const skeleton::MeasureCrop& crop : result.measures) {
        if (crop.index == index) {
            return &crop;
        }
    }
    return nullptr;
}

int hollow_count(const measure::StaffSymbols& symbols) {
    int count = 0;
    for (const measure::NoteHead& head : symbols.noteheads) {
        if (head.fill == measure::NoteHeadFill::kHollow) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE("staff_gallery detect: 高音符尾湾不被收成 hollow 假符头，bar 6/9 恢复 4 个实心符头",
          "[measure][staff][hollow][fixture]") {
    const std::filesystem::path root = test::repo_root();
    REQUIRE_FALSE(root.empty());
    const auto image = common::decode_image(root / "assessment" / "P" / "bass" / "staff_gallery" /
                                            "images" / "page_001.png");
    REQUIRE(image.ok());

    // 与 CLI `--class P --detect-systems` 的 P 分支参数一致（bar 6/9 在 page_001）。
    purify::PurifyOptions purify_options;
    purify_options.input_max_side_px = 8192;
    purify_options.page_max_side_px = 8192;
    purify_options.enable_denoise = false;
    purify_options.min_deskew_deg = 2.0;
    purify_options.detect_systems = true;
    purify_options.source_ids = {"page_001.png"};
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    const auto purified = purify::purify(image.value(), profile, purify_options);
    REQUIRE(purified.ok());
    const auto built = skeleton::build_skeleton(purified.value(), skeleton::SkeletonOptions{});
    REQUIRE(built.ok());
    const skeleton::SkeletonResult& result = built.value();

    // 真实空心仍须保留：bar 1/2 各 1 个全音符环，bar 3 两个二分音符环。
    for (const int index : {1, 2}) {
        INFO("bar " << index);
        const skeleton::MeasureCrop* crop = find_crop(result, index);
        REQUIRE(crop != nullptr);
        const auto read = measure::read_staff_symbols(skeleton::measure_crop_input(*crop),
                                                      measure::StaffSymbolOptions{});
        REQUIRE(read.ok());
        CHECK(read.value().noteheads.size() == 1);
        CHECK(hollow_count(read.value()) == 1);
    }
    {
        const skeleton::MeasureCrop* crop = find_crop(result, 3);
        REQUIRE(crop != nullptr);
        const auto read = measure::read_staff_symbols(skeleton::measure_crop_input(*crop),
                                                      measure::StaffSymbolOptions{});
        REQUIRE(read.ok());
        CHECK(read.value().noteheads.size() == 2);
        CHECK(hollow_count(read.value()) == 2);
    }

    // bar 6/9：旧 detect 几何下是 6 个符头（含 2 个 hollow），符干 [hollow, filled]
    // 让 bar 6 beat 4 的首符头读成 half；修复后应各为 4 个实心符头、4 根单符头符干。
    for (const int index : {6, 9}) {
        INFO("bar " << index);
        const skeleton::MeasureCrop* crop = find_crop(result, index);
        REQUIRE(crop != nullptr);
        const auto read = measure::read_staff_symbols(skeleton::measure_crop_input(*crop),
                                                      measure::StaffSymbolOptions{});
        REQUIRE(read.ok());
        const measure::StaffSymbols& symbols = read.value();
        CHECK(symbols.noteheads.size() == 4);
        CHECK(hollow_count(symbols) == 0);
        REQUIRE(symbols.stems.size() == 4);
        for (const measure::Stem& stem : symbols.stems) {
            REQUIRE(stem.notehead_indices.size() == 1);
            const int head_index = stem.notehead_indices.front();
            REQUIRE(head_index >= 0);
            REQUIRE(static_cast<std::size_t>(head_index) < symbols.noteheads.size());
            CHECK(symbols.noteheads[static_cast<std::size_t>(head_index)].fill ==
                  measure::NoteHeadFill::kFilled);
        }
    }
}
