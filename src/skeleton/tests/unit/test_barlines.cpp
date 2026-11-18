// S3 小节线/反复记号落表与真实页诊断：side 映射、去重、repeat 配对 warning、
// skeleton.json barlines 契约、kletka/hanabi/yuai 真实页 side 核对（env 保护）。
// 检测器本体的单测在 test_marks.cpp。

#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../internal.hpp"

namespace {

using aiaomr::skeleton::BarlineKind;
using aiaomr::skeleton::detail::StructureMarks;

}  // namespace

// --- S3 落表规则（detail::map_system_marks / normalize_barlines）与 JSON 契约 ---

namespace {

using aiaomr::skeleton::BarlineMark;
using aiaomr::skeleton::BarlineSide;
using aiaomr::skeleton::SkeletonResult;

aiaomr::skeleton::SkeletonWarning find_warning(const SkeletonResult& result,
                                               const std::string& code) {
    for (const auto& warning : result.warnings) {
        if (warning.code == code) {
            return warning;
        }
    }
    return {};
}

bool has_warning(const SkeletonResult& result, const std::string& code) {
    for (const auto& warning : result.warnings) {
        if (warning.code == code) {
            return true;
        }
    }
    return false;
}

bool has_barline(const SkeletonResult& result, int measure, BarlineKind kind,
                 BarlineSide side) {
    for (const BarlineMark& mark : result.meta.barlines) {
        if (mark.measure == measure && mark.kind == kind && mark.side == side) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST_CASE("S3 marks: left_edge 映射成 side 与 measure（左侧 start / 右侧 end）",
          "[skeleton][marks][api]") {
    SkeletonResult result;
    StructureMarks marks;
    marks.barlines = {{0, BarlineKind::kSingle, false},
                      {1, BarlineKind::kRepeatStart, true},
                      {1, BarlineKind::kRepeatEnd, false}};
    aiaomr::skeleton::detail::map_system_marks(result, marks, {10, 11, 12});
    REQUIRE(result.meta.barlines.size() == 3);
    CHECK(has_barline(result, 10, BarlineKind::kSingle, BarlineSide::kEnd));
    // |: 在本格左缘 → side=start，measure 就是该显示格（反复段首格）。
    CHECK(has_barline(result, 11, BarlineKind::kRepeatStart, BarlineSide::kStart));
    CHECK(has_barline(result, 11, BarlineKind::kRepeatEnd, BarlineSide::kEnd));
    // 映射结果按 (measure, side, kind) 确定排序。
    CHECK(result.meta.barlines[0].measure == 10);
    CHECK(result.meta.barlines[1].side == BarlineSide::kStart);
    CHECK(result.meta.barlines[2].side == BarlineSide::kEnd);
}

TEST_CASE("S3 marks: barline 全局排序 + (measure,side,kind) 去重", "[skeleton][marks][api]") {
    SkeletonResult result;
    result.meta.barlines = {{7, BarlineKind::kRepeatStart, BarlineSide::kStart},
                            {3, BarlineKind::kSingle, BarlineSide::kEnd},
                            {7, BarlineKind::kRepeatStart, BarlineSide::kStart},
                            {5, BarlineKind::kDouble, BarlineSide::kEnd},
                            {3, BarlineKind::kSingle, BarlineSide::kEnd}};
    aiaomr::skeleton::detail::normalize_barlines(result);
    REQUIRE(result.meta.barlines.size() == 3);
    CHECK(result.meta.barlines[0].measure == 3);
    CHECK(result.meta.barlines[1].measure == 5);
    CHECK(result.meta.barlines[2].measure == 7);
    CHECK(result.meta.barlines[2].side == BarlineSide::kStart);
}

TEST_CASE("S3 marks: 反复 start/end 配对，不闭合给 repeat_unclosed warning",
          "[skeleton][marks][api]") {
    SECTION("成对不告警") {
        SkeletonResult result;
        result.meta.barlines = {{3, BarlineKind::kRepeatStart, BarlineSide::kStart},
                                {6, BarlineKind::kRepeatEnd, BarlineSide::kEnd},
                                {7, BarlineKind::kRepeatStart, BarlineSide::kStart},
                                {10, BarlineKind::kRepeatEnd, BarlineSide::kEnd}};
        aiaomr::skeleton::detail::normalize_barlines(result);
        CHECK_FALSE(has_warning(result, "repeat_unclosed"));
    }
    SECTION("只有 repeat_start（hanabi M67 / yuai M66 情形）") {
        SkeletonResult result;
        result.meta.barlines = {{3, BarlineKind::kRepeatStart, BarlineSide::kStart},
                                {6, BarlineKind::kRepeatEnd, BarlineSide::kEnd},
                                {67, BarlineKind::kRepeatStart, BarlineSide::kStart}};
        aiaomr::skeleton::detail::normalize_barlines(result);
        REQUIRE(has_warning(result, "repeat_unclosed"));
        const auto warning = find_warning(result, "repeat_unclosed");
        CHECK(warning.message.find("67") != std::string::npos);
        CHECK(warning.message.find("repeat_start") != std::string::npos);
    }
    SECTION("只有 repeat_end") {
        SkeletonResult result;
        result.meta.barlines = {{5, BarlineKind::kRepeatEnd, BarlineSide::kEnd}};
        aiaomr::skeleton::detail::normalize_barlines(result);
        REQUIRE(has_warning(result, "repeat_unclosed"));
        CHECK(find_warning(result, "repeat_unclosed").message.find("repeat_end") !=
              std::string::npos);
    }
}

TEST_CASE("S3 marks: skeleton.json barlines 带 kind/side/measure 且确定", "[skeleton][marks][api]") {
    SkeletonResult result;
    result.meta.barlines = {{3, BarlineKind::kRepeatStart, BarlineSide::kStart},
                            {3, BarlineKind::kSingle, BarlineSide::kEnd}};
    const aiaomr::common::Json json = aiaomr::skeleton::to_json(result);
    REQUIRE(json["meta"]["barlines"].size() == 2);
    const auto& first = json["meta"]["barlines"][0];
    CHECK(first["measure"] == 3);
    CHECK(first["kind"] == "repeat_start");
    CHECK(first["side"] == "start");
    CHECK(json["meta"]["barlines"][1]["side"] == "end");
    // 字段齐全且每条形固定三个键；同输入两跑字节一致。
    CHECK(first.size() == 3);
    const std::string once =
        aiaomr::common::write_json_string(aiaomr::skeleton::to_json(result));
    const std::string twice =
        aiaomr::common::write_json_string(aiaomr::skeleton::to_json(result));
    CHECK(once == twice);
}


// --- 真实页诊断：kletka/hanabi/yuai 的 barline side 与反复配对（AIAOMR_ASSESSMENT_DIR 设了才跑） ---

namespace {

struct RepeatPoint {
    int measure;
    aiaomr::skeleton::BarlineKind kind;
    aiaomr::skeleton::BarlineSide side;
};

struct BarlineUnitSpec {
    const char* unit;
    const char* cls;   // "P" | "V"
    std::vector<RepeatPoint> repeat_points;
    int repeat_start_total;
    int repeat_end_total;
    int repeat_unclosed_warnings;
};

aiaomr::purify::PurifiedSet build_purified(const std::filesystem::path& assessment_dir,
                                           const std::string& cls, const std::string& unit) {
    using aiaomr::common::Result;
    std::vector<std::filesystem::path> paths;
    const std::filesystem::path image_dir = assessment_dir / cls / unit / "images";
    for (const auto& entry : std::filesystem::directory_iterator(image_dir)) {
        const std::string ext = entry.path().extension().string();
        if (ext == ".png" || ext == ".jpg" || ext == ".jpeg") {
            paths.push_back(entry.path());
        }
    }
    std::sort(paths.begin(), paths.end());
    REQUIRE_FALSE(paths.empty());
    std::vector<aiaomr::common::Image> images;
    images.reserve(paths.size());
    for (const auto& path : paths) {
        auto image = aiaomr::common::decode_image(path);
        REQUIRE(image);
        images.push_back(image.take());
    }
    aiaomr::recognition::ImageProfile profile;
    aiaomr::purify::PurifyOptions options;
    if (cls == "P") {
        profile.cls = aiaomr::recognition::InputClass::kP;
        options.max_side_px = 8192;
        options.enable_denoise = false;
        options.min_deskew_deg = 2.0;
    } else {
        profile.cls = aiaomr::recognition::InputClass::kV;
        options.stitch_gaps = true;
        options.clean_video_ui = true;
        options.system_stitch = true;
    }
    auto set = aiaomr::purify::purify(std::span<const aiaomr::common::Image>(images), profile,
                                      options);
    REQUIRE(set);
    REQUIRE_FALSE(set.value().pages.empty());
    return set.take();
}

aiaomr::skeleton::SkeletonResult build_unit(const std::filesystem::path& assessment_dir,
                                            const std::string& cls, const std::string& unit) {
    const aiaomr::purify::PurifiedSet set = build_purified(assessment_dir, cls, unit);
    aiaomr::skeleton::SkeletonOptions options;
    options.video_scale = cls == "V";
    auto result = aiaomr::skeleton::build_skeleton(set, options);
    REQUIRE(result.ok());
    return result.take();
}

int count_warnings(const aiaomr::skeleton::SkeletonResult& result, const std::string& code) {
    int count = 0;
    for (const auto& warning : result.warnings) {
        if (warning.code == code) {
            ++count;
        }
    }
    return count;
}

const aiaomr::skeleton::MeasureCrop* measure_by_index(
    const aiaomr::skeleton::SkeletonResult& result, int index) {
    for (const auto& measure : result.measures) {
        if (measure.index == index) {
            return &measure;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("S3 barline 诊断：6 单元中 kletka/hanabi/yuai 的 side 与 repeat 配对",
          "[skeleton][marks][.barlines]") {
    const char* dir = std::getenv("AIAOMR_ASSESSMENT_DIR");
    if (dir == nullptr) {
        SUCCEED("AIAOMR_ASSESSMENT_DIR not set; skip");
        return;
    }
    const std::filesystem::path assessment_dir = dir;
    const char* out_env = std::getenv("AIAOMR_MARKS_OUT_DIR");
    const std::filesystem::path out_dir =
        out_env != nullptr ? std::filesystem::path(out_env)
                           : std::filesystem::path("build/team/marks/out");
    std::error_code error;
    std::filesystem::create_directories(out_dir, error);

    const std::vector<BarlineUnitSpec> specs = {
        {"kletka", "P",
         {{3, aiaomr::skeleton::BarlineKind::kRepeatStart, aiaomr::skeleton::BarlineSide::kStart},
          {6, aiaomr::skeleton::BarlineKind::kRepeatEnd, aiaomr::skeleton::BarlineSide::kEnd},
          {7, aiaomr::skeleton::BarlineKind::kRepeatStart, aiaomr::skeleton::BarlineSide::kStart},
          {10, aiaomr::skeleton::BarlineKind::kRepeatEnd, aiaomr::skeleton::BarlineSide::kEnd},
          {59, aiaomr::skeleton::BarlineKind::kRepeatStart, aiaomr::skeleton::BarlineSide::kStart},
          {62, aiaomr::skeleton::BarlineKind::kRepeatEnd, aiaomr::skeleton::BarlineSide::kEnd}},
         7,
         7,
         0},
        {"hanabi", "V",
         // |: 在 M67/M68 边界上，归右侧格 M68 的左缘（旧实现错记成 M67 右缘）。
         {{68, aiaomr::skeleton::BarlineKind::kRepeatStart, aiaomr::skeleton::BarlineSide::kStart}},
         1,
         0,
         1},
        {"yuai", "V",
         {{66, aiaomr::skeleton::BarlineKind::kRepeatStart, aiaomr::skeleton::BarlineSide::kStart}},
         1,
         0,
         1},
    };
    aiaomr::common::Json summary = aiaomr::common::Json::array();
    for (const BarlineUnitSpec& spec : specs) {
        const aiaomr::skeleton::SkeletonResult result =
            build_unit(assessment_dir, spec.cls, spec.unit);
        const auto& barlines = result.meta.barlines;
        // side 只能是 start/end；(measure,side,kind) 必须唯一（去重生效）。
        std::set<std::tuple<int, int, int>> seen;
        for (const auto& mark : barlines) {
            const int side = mark.side == aiaomr::skeleton::BarlineSide::kStart ? 0 : 1;
            CHECK(seen.insert({mark.measure, side, static_cast<int>(mark.kind)}).second);
        }
        // 反复点：measure + kind + side 精确匹配。
        for (const RepeatPoint& point : spec.repeat_points) {
            bool found = false;
            for (const auto& mark : barlines) {
                if (mark.measure == point.measure && mark.kind == point.kind &&
                    mark.side == point.side) {
                    found = true;
                    break;
                }
            }
            INFO("unit " << spec.unit << " repeat point M" << point.measure);
            CHECK(found);
        }
        CHECK(count_warnings(result, "repeat_unclosed") == spec.repeat_unclosed_warnings);
        CHECK(result.meta.endings.empty());
        CHECK(result.meta.navigations.empty());
        // JSON：每条 barline 都带 side 字段。
        const aiaomr::common::Json json = aiaomr::skeleton::to_json(result);
        int repeat_starts = 0;
        int repeat_ends = 0;
        for (const auto& entry : json["meta"]["barlines"]) {
            CHECK(entry.contains("side"));
            const std::string side = entry["side"].get<std::string>();
            CHECK((side == "start" || side == "end"));
            const std::string kind = entry["kind"].get<std::string>();
            if (kind == "repeat_start") {
                ++repeat_starts;
                CHECK(side == "start");
            } else if (kind == "repeat_end") {
                ++repeat_ends;
                CHECK(side == "end");
            }
        }
        CHECK(repeat_starts == spec.repeat_start_total);
        CHECK(repeat_ends == spec.repeat_end_total);
        aiaomr::common::Json item;
        item["unit"] = spec.unit;
        item["measures"] = static_cast<int>(result.measures.size());
        item["barlines"] = static_cast<int>(barlines.size());
        item["repeat_start"] = repeat_starts;
        item["repeat_end"] = repeat_ends;
        item["repeat_unclosed"] = count_warnings(result, "repeat_unclosed");
        summary.push_back(std::move(item));
    }

    // 裁片裁切不回归：kletka M3 起点 |: 在首格内，裁片需 header_clipped 且左缘被提过。
    const aiaomr::skeleton::SkeletonResult kletka =
        build_unit(assessment_dir, "P", "kletka");
    const auto* measure3 = measure_by_index(kletka, 3);
    REQUIRE(measure3 != nullptr);
    CHECK(measure3->header_clipped);
    CHECK_FALSE(measure3->image.empty());
    const auto& system = kletka.meta.systems.at(
        static_cast<std::size_t>(measure3->system - 1));
    CHECK(measure3->box.x > system.band.x);

    std::ofstream stream(out_dir / "barlines_diag.json", std::ios::binary);
    stream << aiaomr::common::write_json_string(summary) << "\n";
}
