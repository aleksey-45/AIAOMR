// S3b 系统 header（谱号/调号/拍号/header_right）单测 + P 三曲真实页诊断。
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"

#include "../../internal.hpp"
#include "marks_test_utils.hpp"

namespace {

using aiaomr::skeleton::Clef;
using aiaomr::skeleton::detail::SystemHeader;
using aiaomr::skeleton::test::draw_bass_clef;
using aiaomr::skeleton::test::draw_beat_type_digit;
using aiaomr::skeleton::test::draw_flat;
using aiaomr::skeleton::test::draw_staves;
using aiaomr::skeleton::test::fill_rect;
using aiaomr::skeleton::test::make_rgb;
using aiaomr::skeleton::test::make_system;

constexpr int kSpacing = 20;
constexpr int kStaffTop = 100;
constexpr int kStaffX0 = 60;
constexpr int kStaffX1 = 1100;

struct HeaderPage {
    aiaomr::common::Image image;
    aiaomr::skeleton::detail::SystemCore system;
};

HeaderPage make_header_page(bool with_clef, bool with_flats, bool with_time,
                            bool draw_content = true) {
    HeaderPage page;
    page.image = make_rgb(1200, 400);
    page.system = make_system(0, kStaffTop, kSpacing, kStaffX0, kStaffX1);
    draw_staves(page.image, page.system, kStaffX0, kStaffX1);
    int x = 70;
    if (with_clef) {
        draw_bass_clef(page.image, x, kStaffTop, kSpacing);
        x += static_cast<int>(2.3 * kSpacing) + 3 + 7;   // 谱号块 + 圆点列
        x += 14;                                         // 圆点列到调号约 0.7deg
    }
    if (with_flats) {
        draw_flat(page.image, x, kStaffTop, kSpacing);
        x += 9;
        draw_flat(page.image, x, kStaffTop, kSpacing);
        x += static_cast<int>(0.25 * kSpacing) + 2;
    }
    if (with_time) {
        x += static_cast<int>(0.9 * kSpacing);
        draw_beat_type_digit(page.image, 4, x, kStaffTop + 2, 36);
        draw_beat_type_digit(page.image, 4, x, kStaffTop + static_cast<int>(2.0 * kSpacing) + 2,
                             36);
    }
    if (draw_content) {
        // 首格内容（音符状墨块）：header_right 必须落在它左侧，不能切内容。
        fill_rect(page.image, 380, kStaffTop + 20, 30, 24);
    }
    return page;
}

}  // namespace

TEST_CASE("S3 header: 低音谱号 + 两个降号（续行系统）", "[skeleton][meta][header]") {
    HeaderPage page = make_header_page(true, true, false);
    const auto gray = aiaomr::skeleton::test::to_gray_of(page.image);
    const SystemHeader header = aiaomr::skeleton::detail::detect_system_header(
        gray, page.system, aiaomr::skeleton::detail::adaptive_cut(gray));
    CHECK(header.clef == Clef::kBass);
    CHECK(header.clef_explicit);
    CHECK(header.key_explicit);
    CHECK(header.key_fifths == -2);
    CHECK_FALSE(header.time_explicit);
    CHECK(header.beats == 0);
    CHECK(header.warnings.empty());
    // header_right 在调号右侧、内容左侧（旧 v0 的 headerX1 语义）。
    CHECK(header.header_right > 0);
    CHECK(header.header_right < 380);
}

TEST_CASE("S3 header: 首系统调号 + 4/4 拍号", "[skeleton][meta][header]") {
    HeaderPage page = make_header_page(true, true, true);
    const auto gray = aiaomr::skeleton::test::to_gray_of(page.image);
    const SystemHeader header = aiaomr::skeleton::detail::detect_system_header(
        gray, page.system, aiaomr::skeleton::detail::adaptive_cut(gray));
    CHECK(header.clef == Clef::kBass);
    CHECK(header.key_fifths == -2);
    CHECK(header.time_explicit);
    CHECK(header.beats == 4);
    CHECK(header.beat_type == 4);
    CHECK(header.warnings.empty());
    CHECK(header.header_right > 0);
    CHECK(header.header_right < 380);
}

TEST_CASE("S3 header: 无谱号字形给 warning 而不是猜", "[skeleton][meta][header]") {
    HeaderPage page = make_header_page(false, true, false);
    const auto gray = aiaomr::skeleton::test::to_gray_of(page.image);
    const SystemHeader header = aiaomr::skeleton::detail::detect_system_header(
        gray, page.system, aiaomr::skeleton::detail::adaptive_cut(gray));
    CHECK(header.clef == Clef::kUnknown);
    CHECK_FALSE(header.clef_explicit);
    bool has_clef_warning = false;
    for (const auto& warning : header.warnings) {
        has_clef_warning = has_clef_warning || warning.code == "clef_not_found";
    }
    CHECK(has_clef_warning);
}

TEST_CASE("S3 header: 拍号候选存在但数字不可读才 warning", "[skeleton][meta][header]") {
    HeaderPage page = make_header_page(true, true, false);
    // 谱表内一列上下两根细横条：满足拍号列段"上下两半都有墨"的形状判据，但不是 2/4 数字。
    const int x = 175;
    fill_rect(page.image, x, kStaffTop, kSpacing, 3);
    fill_rect(page.image, x, kStaffTop + static_cast<int>(3.7 * kSpacing), kSpacing, 3);
    const auto gray = aiaomr::skeleton::test::to_gray_of(page.image);
    const SystemHeader header = aiaomr::skeleton::detail::detect_system_header(
        gray, page.system, aiaomr::skeleton::detail::adaptive_cut(gray));
    CHECK_FALSE(header.time_explicit);
    bool has_time_warning = false;
    for (const auto& warning : header.warnings) {
        has_time_warning = has_time_warning || warning.code == "time_uncertain";
    }
    CHECK(has_time_warning);
}

TEST_CASE("S3 header: 无 header 字形时不硬猜 header_right", "[skeleton][meta][header]") {
    HeaderPage page = make_header_page(false, false, false);
    const auto gray = aiaomr::skeleton::test::to_gray_of(page.image);
    const SystemHeader header = aiaomr::skeleton::detail::detect_system_header(
        gray, page.system, aiaomr::skeleton::detail::adaptive_cut(gray));
    CHECK(header.header_right == 0);
    bool has_warning = false;
    for (const auto& warning : header.warnings) {
        has_warning = has_warning || warning.code == "header_not_found";
    }
    CHECK(has_warning);
}

// --- 真实 P 页诊断（默认跳过；AIAOMR_ASSESSMENT_DIR 设了才跑） ---

namespace {

struct UnitExpectation {
    const char* unit;
    int key_fifths;
};

int run_unit_diagnostic(const std::filesystem::path& assessment_dir,
                        const std::filesystem::path& out_dir, const UnitExpectation& expected) {
    using namespace aiaomr::skeleton;
    const std::filesystem::path image_dir = assessment_dir / "P" / expected.unit / "images";
    std::vector<std::filesystem::path> images;
    for (const auto& entry : std::filesystem::directory_iterator(image_dir)) {
        if (entry.path().extension() == ".png") {
            images.push_back(entry.path());
        }
    }
    std::sort(images.begin(), images.end());
    REQUIRE_FALSE(images.empty());
    aiaomr::common::Json pages = aiaomr::common::Json::array();
    int systems_total = 0;
    int header_warnings = 0;
    int mark_warnings = 0;
    int time_count = 0;
    int repeat_count = 0;
    for (std::size_t page_index = 0; page_index < images.size(); ++page_index) {
        auto image = aiaomr::common::decode_image(images[page_index]);
        REQUIRE(image);
        aiaomr::recognition::ImageProfile profile;
        profile.cls = aiaomr::recognition::InputClass::kP;
        aiaomr::purify::PurifyOptions options;
        options.max_side_px = 8192;
        options.enable_denoise = false;
        options.min_deskew_deg = 2.0;
        auto set = aiaomr::purify::purify(image.value(), profile, options);
        REQUIRE(set);
        REQUIRE_FALSE(set.value().pages.empty());
        const aiaomr::purify::PurifiedPage& page = set.value().pages.front();
        const detail::Gray gray = detail::to_gray(page.image);
        const aiaomr::common::Rect content = aiaomr::common::intersect(
            page.content, aiaomr::common::Rect{0, 0, gray.width, gray.height});
        const double cut = detail::adaptive_cut(gray);
        std::vector<SkeletonWarning> page_warnings;
        const std::vector<detail::SystemCore> systems =
            detail::find_systems(gray, static_cast<int>(page_index), page_warnings);
        REQUIRE_FALSE(systems.empty());
        aiaomr::common::Json json_systems = aiaomr::common::Json::array();
        for (const detail::SystemCore& system : systems) {
            ++systems_total;
            std::vector<SkeletonWarning> box_warnings;
            const std::vector<aiaomr::common::Rect> boxes =
                detail::find_measure_boxes(gray, system, content, cut, box_warnings);
            REQUIRE_FALSE(boxes.empty());
            const detail::SystemHeader header = detail::detect_system_header(gray, system, cut);
            const detail::StructureMarks marks =
                detail::detect_structure_marks(gray, system, boxes, cut);
            // 三曲每个系统都重印低音谱号与调号，拍号只在首系统/换拍处。
            CHECK(header.clef == Clef::kBass);
            CHECK(header.clef_explicit);
            CHECK(header.key_explicit);
            CHECK(header.key_fifths == expected.key_fifths);
            header_warnings += static_cast<int>(header.warnings.size());
            mark_warnings += static_cast<int>(marks.warnings.size());
            if (header.time_explicit) {
                ++time_count;
                CHECK(header.beats > 0);
                CHECK(header.beat_type > 0);
            }
            // header_right 必须落在首个显示格内、且不覆盖整格（内容仍在右侧）。
            CHECK(header.header_right > 0);
            CHECK(header.header_right < boxes.front().x1());
            // P 三曲没有 volta/导航记号：不能产假阳性。
            CHECK(marks.endings.empty());
            CHECK(marks.navigations.empty());
            repeat_count += static_cast<int>(marks.repeats.size());
            aiaomr::common::Json json_system;
            json_system["index"] = systems_total;
            json_system["clef"] = header.clef == Clef::kBass ? "bass" : "unknown";
            json_system["key_fifths"] = header.key_fifths;
            json_system["time_explicit"] = header.time_explicit;
            json_system["beats"] = header.beats;
            json_system["beat_type"] = header.beat_type;
            json_system["header_right"] = header.header_right;
            json_system["barlines"] = aiaomr::common::Json::array();
            for (const auto& hit : marks.barlines) {
                json_system["barlines"].push_back(
                    aiaomr::common::Json{{"box", hit.box}, {"kind", (int)hit.kind}});
            }
            json_system["repeats"] = aiaomr::common::Json::array();
            for (const auto& hit : marks.repeats) {
                json_system["repeats"].push_back(
                    aiaomr::common::Json{{"box", hit.box}, {"times", hit.times}});
            }
            json_systems.push_back(std::move(json_system));
        }
        pages.push_back(aiaomr::common::Json{{"page", (int)page_index},
                                             {"systems", std::move(json_systems)}});
    }
    aiaomr::common::Json root;
    root["schema_version"] = 1;
    root["unit"] = expected.unit;
    root["systems"] = systems_total;
    root["header_warnings"] = header_warnings;
    root["mark_warnings"] = mark_warnings;
    root["time_explicit_systems"] = time_count;
    root["repeats"] = repeat_count;
    root["pages"] = std::move(pages);
    std::error_code error;
    std::filesystem::create_directories(out_dir, error);
    std::ofstream stream(out_dir / (std::string("diag_") + expected.unit + ".json"),
                         std::ios::binary);
    stream << aiaomr::common::write_json_string(root) << "\n";
    CHECK(header_warnings == 0);
    CHECK(mark_warnings == 0);
    // 拍号只在真正印了拍号的系统上出现；P 三曲实测各 1 个（首系统）。
    CHECK(time_count == 1);
    return repeat_count;
}

}  // namespace

TEST_CASE("S3 header 诊断：P 三曲每系统 clef/key/time/header_right", "[skeleton][meta][.assessment]") {
    const char* dir = std::getenv("AIAOMR_ASSESSMENT_DIR");
    if (dir == nullptr) {
        SUCCEED("AIAOMR_ASSESSMENT_DIR not set; skip");
        return;
    }
    const char* out_env = std::getenv("AIAOMR_MARKS_OUT_DIR");
    const std::filesystem::path out_dir =
        out_env != nullptr ? std::filesystem::path(out_env)
                           : std::filesystem::path("build/team/marks/out");
    const std::filesystem::path assessment_dir = dir;
    run_unit_diagnostic(assessment_dir, out_dir, {"kletka", -2});
    run_unit_diagnostic(assessment_dir, out_dir, {"night_dancer", -2});
    run_unit_diagnostic(assessment_dir, out_dir, {"old_man_and_sea", -1});
}
