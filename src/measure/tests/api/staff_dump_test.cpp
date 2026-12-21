#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;

namespace {

// 直接构造 StaffSymbols，不生成任何图片；本测试只校验 staff.json 的 schema/计数/确定性。
// 真实图像测试见 tests/unit/test_staff_fixture.cpp（从 assessment 派生）。
measure::StaffSymbols make_symbols() {
    measure::StaffSymbols symbols;
    symbols.index = 3;

    measure::NoteHead head;
    head.box = common::Rect{10, 20, 12, 10};
    head.cx = 16.0f;
    head.cy = 25.0f;
    head.fill = measure::NoteHeadFill::kFilled;
    head.position = measure::NoteHeadPosition::kOnLine;
    head.line_index = 2;
    head.dotted = true;
    head.dot_count = 1;
    head.accidental = measure::AccidentalKind::kSharp;
    symbols.noteheads.push_back(head);

    measure::NoteHead second;
    second.box = common::Rect{40, 20, 12, 10};
    second.cx = 46.0f;
    second.cy = 25.0f;
    second.fill = measure::NoteHeadFill::kFilled;
    second.position = measure::NoteHeadPosition::kOnLine;
    second.line_index = 2;
    symbols.noteheads.push_back(second);

    measure::Stem stem;
    stem.box = common::Rect{16, 20, 2, 30};
    stem.x = 17.0f;
    stem.y_top = 20.0f;
    stem.y_bottom = 50.0f;
    stem.up = true;
    stem.length_deg = 1.5f;
    stem.notehead_indices = {0};
    stem.beam_layers = 1;
    stem.flag_hooks = 0;
    symbols.stems.push_back(stem);

    measure::BeamMark beam;
    beam.quad = {common::PointF{18.0f, 18.0f}, common::PointF{40.0f, 18.0f},
                 common::PointF{40.0f, 26.0f}, common::PointF{18.0f, 26.0f}};
    beam.layer = 1;
    beam.stems = {0};
    symbols.beams.push_back(beam);

    measure::FlagMark flag;
    flag.stem_index = 0;
    flag.hook_index = 1;
    flag.box = common::Rect{18, 18, 8, 20};
    flag.centerline = {common::PointF{18.0f, 18.0f}, common::PointF{24.0f, 30.0f}};
    symbols.flags.push_back(flag);

    measure::ConnectorMark connector;
    connector.kind = "tie";
    connector.from_head = 0;
    connector.to_head = 1;
    connector.box = common::Rect{18, 32, 28, 6};
    connector.points = {common::PointF{18.0f, 34.0f}, common::PointF{32.0f, 38.0f},
                        common::PointF{45.0f, 34.0f}};
    symbols.connectors.push_back(connector);

    measure::StaffSlide slide;
    slide.from_head = 0;
    slide.to_head = 1;
    slide.box = common::Rect{18, 32, 28, 6};
    slide.points = {common::PointF{18.0f, 34.0f}, common::PointF{45.0f, 38.0f}};
    symbols.slides.push_back(slide);

    measure::StaffSlidePair pair;
    pair.kind = measure::StaffSlidePairKind::kLegatoSlide;
    pair.from_head = 0;
    pair.to_head = 1;
    pair.slide_box = slide.box;
    pair.slide_points = slide.points;
    pair.arc_box = common::Rect{18, 40, 28, 6};
    pair.arc_points = {common::PointF{18.0f, 42.0f}, common::PointF{45.0f, 40.0f}};
    symbols.slide_pairs.push_back(pair);

    measure::Accidental accidental;
    accidental.box = common::Rect{1, 22, 8, 22};
    accidental.kind = measure::AccidentalKind::kSharp;
    accidental.notehead_index = 0;
    accidental.center_x = 5.0f;
    accidental.center_y = 33.0f;
    accidental.confidence = 0.9f;
    symbols.accidentals.push_back(accidental);

    measure::DotMark dot;
    dot.box = common::Rect{28, 24, 4, 4};
    dot.notehead_index = 0;
    dot.center_x = 30.0f;
    dot.center_y = 26.0f;
    dot.confidence = 0.9f;
    symbols.dots.push_back(dot);
    return symbols;
}

// 受限环境里子进程可能不能写系统临时目录；先试系统临时目录，失败退到当前工作目录。
fs::path writable_temp_dir(const std::string& name) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string unique = name + "_" + std::to_string(stamp);
    std::vector<fs::path> bases;
    std::error_code ec;
    if (const fs::path base = fs::temp_directory_path(ec); !ec) {
        bases.push_back(base);
    }
    bases.push_back(fs::current_path(ec));
    for (const fs::path& base : bases) {
        const fs::path candidate = base / unique;
        std::error_code create_error;
        fs::create_directories(candidate, create_error);
        if (!create_error) {
            return candidate;
        }
    }
    return {};
}

std::string read_bytes(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

} // namespace

TEST_CASE("staff dump: staff.json 的 schema 与计数自洽") {
    const std::vector<measure::StaffSymbols> all{make_symbols()};
    const fs::path dir = writable_temp_dir("aiaomr_staff_dump_test");
    REQUIRE_FALSE(dir.empty());
    std::error_code ignored;

    measure::dump_staff(all, common::DumpOptions{dir, false, true});
    const auto parsed = common::parse_json_file(dir / "staff.json");
    REQUIRE(parsed.ok());
    const common::Json& json = parsed.value();
    CHECK(json.at("schema_version").get<int>() == 6);
    CHECK(json.at("layer").get<std::string>() == "staff");
    REQUIRE(json.at("cells").size() == 1);
    CHECK(json.at("cells")[0].at("index").get<int>() == 3);
    CHECK(json.at("cells")[0].at("noteheads").size() == all[0].noteheads.size());
    CHECK(json.at("cells")[0].at("stems").size() == all[0].stems.size());
    CHECK(json.at("cells")[0].at("beams").size() == all[0].beams.size());
    CHECK(json.at("cells")[0].at("flags").size() == all[0].flags.size());
    CHECK(json.at("cells")[0].at("connectors").size() == all[0].connectors.size());
    CHECK(json.at("cells")[0].at("slides").size() == all[0].slides.size());
    REQUIRE(json.at("cells")[0].at("slide_pairs").size() == 1);
    const common::Json& pair = json.at("cells")[0].at("slide_pairs")[0];
    CHECK(pair.at("kind").get<std::string>() == "legato_slide");
    CHECK(pair.at("from_head").get<int>() == 0);
    CHECK(pair.at("to_head").get<int>() == 1);
    CHECK(pair.at("slide").at("box").size() == 4);
    CHECK(pair.at("slide").at("points").size() == 2);
    CHECK(pair.at("arc").at("box").size() == 4);
    CHECK(pair.at("arc").at("points").size() == 2);
    CHECK(json.at("cells")[0].at("accidentals").size() == all[0].accidentals.size());
    CHECK(json.at("cells")[0].at("dots").size() == all[0].dots.size());
    CHECK(json.at("cells")[0].at("stems")[0].at("beam_layers").get<int>() == 1);
    CHECK(json.at("cells")[0].at("stems")[0].at("flag_hooks").get<int>() == 0);
    CHECK(json.at("cells")[0].at("beams")[0].at("quad").size() == 4);
    CHECK(json.at("cells")[0].at("flags")[0].at("centerline").size() == 2);
    const common::Json& connector = json.at("cells")[0].at("connectors")[0];
    CHECK(connector.at("kind").get<std::string>() == "tie");
    CHECK(connector.at("from_head").get<int>() == 0);
    CHECK(connector.at("to_head").get<int>() == 1);
    CHECK(connector.at("box").size() == 4);
    CHECK(connector.at("points").size() == 3);
    CHECK(connector.at("points")[1].at(1).get<double>() == 38.0);
    CHECK(json.at("summary").at("cells").get<int>() == 1);
    CHECK(json.at("summary").at("beams").get<int>() == 1);
    CHECK(json.at("summary").at("flags").get<int>() == 1);
    CHECK(json.at("summary").at("connectors").get<int>() == 1);
    CHECK(json.at("summary").at("slides").get<int>() == 1);
    CHECK(json.at("summary").at("slide_pairs").get<int>() == 1);
    CHECK(json.at("summary").at("legato_slide_to").get<int>() == 1);
    CHECK(json.at("summary").at("shift_slide_to").get<int>() == 0);
    CHECK(json.at("summary").at("accidentals").get<int>() == 1);
    CHECK(json.at("summary").at("dots").get<int>() == 1);
    CHECK(json.at("cells")[0].at("accidentals")[0].at("kind").get<std::string>() == "sharp");
    CHECK(json.at("cells")[0].at("accidentals")[0].at("notehead_index").get<int>() == 0);
    CHECK(json.at("cells")[0].at("dots")[0].at("notehead_index").get<int>() == 0);
    // 符头必须带 box/position/fill 三类字段（下游按名字取）。
    if (!all[0].noteheads.empty()) {
        const common::Json& head = json.at("cells")[0].at("noteheads")[0];
        CHECK(head.at("box").size() == 4);
        CHECK(head.contains("position"));
        CHECK(head.contains("fill"));
        CHECK(head.at("dotted").get<bool>());
        CHECK(head.at("dot_count").get<int>() == 1);
        CHECK(head.at("accidental").get<std::string>() == "sharp");
    }
    fs::remove_all(dir, ignored);
}

TEST_CASE("staff dump: 同输入连写两次逐字节一致") {
    const std::vector<measure::StaffSymbols> all{make_symbols()};
    const fs::path dir = writable_temp_dir("aiaomr_staff_dump_test2");
    REQUIRE_FALSE(dir.empty());
    std::error_code ignored;

    measure::dump_staff(all, common::DumpOptions{dir, false, true});
    const std::string first = read_bytes(dir / "staff.json");
    REQUIRE_FALSE(first.empty());
    measure::dump_staff(all, common::DumpOptions{dir, false, true});
    CHECK(first == read_bytes(dir / "staff.json"));
    fs::remove_all(dir, ignored);
}
