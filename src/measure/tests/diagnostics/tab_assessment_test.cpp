// M3-TAB 真实页诊断（默认跳过）：AIAOMR_ASSESSMENT_DIR 设置时跑 P 三曲 + V 三曲
// （hanabi/yuai/stay_with_me）的 skeleton 裁片，逐格调 read_measure，统计 columns/notes/
// 原因码。V 只作记录/smoke，不做准确率承诺。产物写 AIAOMR_DIAG_OUT（未设置则写测试临时目录），
// 默认 ctest 不设 env，不读 assessment、不落盘。
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "../test_helpers.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;
namespace fs = std::filesystem;

namespace {

struct UnitSpec {
    const char* id;
    bool video;   // V 类：视频尺度 + 系统带拼接
};

constexpr UnitSpec kUnits[] = {
    {"kletka", false},
    {"night_dancer", false},
    {"old_man_and_sea", false},
    {"hanabi", true},
    {"yuai", true},
    {"stay_with_me", true},
};

std::vector<fs::path> list_images(const fs::path& dir) {
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir)) {
        const std::string extension = entry.path().extension().string();
        if (entry.is_regular_file() &&
            (extension == ".png" || extension == ".jpg" || extension == ".jpeg")) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

purify::PurifyOptions purify_options_for(bool video) {
    purify::PurifyOptions options;
    if (video) {
        options.stitch_gaps = true;
        options.clean_video_ui = true;
        options.system_stitch = true;
    } else {
        // 与 CLI 的 P 分支一致：长页保留 8192 长边、关 denoise、只处理 >2 度倾斜。
        options.input_max_side_px = 8192;
        options.page_max_side_px = 8192;
        options.enable_denoise = false;
        options.min_deskew_deg = 2.0;
    }
    return options;
}

}  // namespace

TEST_CASE("measure diagnostics: P 三曲 + V 三曲真实页 TAB 统计（env 保护）",
          "[measure][diagnostic]") {
    const char* assessment_env = std::getenv("AIAOMR_ASSESSMENT_DIR");
    if (assessment_env == nullptr || *assessment_env == '\0') {
        SUCCEED("AIAOMR_ASSESSMENT_DIR 未设置，跳过真实页诊断");
        return;
    }
    const fs::path root(assessment_env);
    fs::path out_dir;
    if (const char* diag_env = std::getenv("AIAOMR_DIAG_OUT");
        diag_env != nullptr && *diag_env != '\0') {
        out_dir = fs::path(diag_env);
    } else {
        out_dir = measure::test::make_temp_dir("tab_assessment");
    }
    std::error_code ignored;
    fs::create_directories(out_dir, ignored);

    common::Json summary;
    summary["schema_version"] = 1;
    summary["layer"] = "measure";
    summary["normalization"] = "lengths in TAB string spacing; x_ratio = column center / crop width";
    common::Json units = common::Json::array();
    for (const UnitSpec& unit : kUnits) {
        const fs::path images_dir =
            root / (unit.video ? "V" : "P") / unit.id / "images";
        INFO("unit: " << unit.id);
        REQUIRE(fs::is_directory(images_dir));
        const std::vector<fs::path> files = list_images(images_dir);
        REQUIRE_FALSE(files.empty());

        std::vector<common::Image> images;
        images.reserve(files.size());
        for (const fs::path& file : files) {
            auto decoded = common::decode_image(file);
            REQUIRE(decoded.ok());
            images.push_back(decoded.take());
        }
        recognition::ImageProfile profile;
        profile.cls = unit.video ? recognition::InputClass::kV : recognition::InputClass::kP;
        purify::PurifyOptions purify_options = purify_options_for(unit.video);
        for (const fs::path& file : files) {
            purify_options.source_ids.push_back(file.filename().string());
        }
        const auto purified = purify::purify(
            std::span<const common::Image>(images.data(), images.size()), profile,
            purify_options);
        REQUIRE(purified.ok());
        skeleton::SkeletonOptions skeleton_options;
        skeleton_options.video_scale = unit.video;
        const auto skeleton_result =
            skeleton::build_skeleton(purified.value(), skeleton_options);
        REQUIRE(skeleton_result.ok());
        const skeleton::SkeletonResult& skeleton = skeleton_result.value();

        int cells = 0;
        int columns = 0;
        int notes = 0;
        int tied = 0;
        int abstained = 0;
        std::map<std::string, int> abstain_reasons;
        std::map<std::string, int> evidence_kinds;
        for (const skeleton::MeasureCrop& crop : skeleton.measures) {
            measure::MeasureContext context;
            context.strings = skeleton.meta.string_count;
            context.video_scale = unit.video;
            const auto data = measure::read_measure(crop, context, measure::ReadOptions{});
            REQUIRE(data.ok());
            ++cells;
            columns += static_cast<int>(data.value().columns.size());
            for (const measure::TabColumn& column : data.value().columns) {
                notes += static_cast<int>(column.notes.size());
                tied += static_cast<int>(std::count_if(
                    column.notes.begin(), column.notes.end(),
                    [](const measure::TabNote& note) { return note.tied; }));
            }
            if (data.value().abstain.has_value()) {
                ++abstained;
                ++abstain_reasons[data.value().abstain->reason];
            }
            for (const measure::Evidence& evidence : data.value().evidence) {
                ++evidence_kinds[evidence.kind];
            }
        }
        common::Json reasons_json = common::Json::object();
        for (const auto& [reason, count] : abstain_reasons) {
            reasons_json[reason] = count;
        }
        common::Json evidence_json = common::Json::object();
        for (const auto& [kind, count] : evidence_kinds) {
            evidence_json[kind] = count;
        }
        common::Json unit_json;
        unit_json["unit"] = unit.id;
        unit_json["class"] = unit.video ? "V" : "P";
        unit_json["pages"] = static_cast<int>(files.size());
        unit_json["cells"] = cells;
        unit_json["columns"] = columns;
        unit_json["notes"] = notes;
        unit_json["tied_notes"] = tied;
        unit_json["abstained"] = abstained;
        unit_json["abstain_reasons"] = std::move(reasons_json);
        unit_json["evidence_kinds"] = std::move(evidence_json);
        units.push_back(std::move(unit_json));
        CHECK(columns >= 0);
    }
    summary["units"] = std::move(units);
    const fs::path output = out_dir / "tab_assessment.json";
    std::ofstream stream(output, std::ios::binary);
    REQUIRE(stream.good());
    stream << common::write_json_string(summary) << "\n";
    stream.close();
    CHECK(fs::is_regular_file(output));
}
