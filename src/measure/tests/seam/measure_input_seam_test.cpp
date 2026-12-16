// A12-2 输入契约 seam：四个 reader 只收 skeleton::MeasureInput；阶段编排由 measure 层内投影
// MeasureInput/MeasureNeighbor；measure 生产代码零 MeasureCrop（仅 api/cells.cpp 调投影 helper）。
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

namespace {

common::Image white_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(width) * height, 245);
    return image;
}

void plot(common::Image& image, int x, int y) {
    if (x >= 0 && y >= 0 && x < image.width && y < image.height) {
        image.row(y)[x] = 30;
    }
}

// 合成小带（非页面样本）：5 条谱线 + 1 个实心符头（参数同 test_measure_cells）。
common::Image staff_image() {
    common::Image image = white_image(280, 150);
    for (int line = 0; line < 5; ++line) {
        for (int x = 0; x < image.width; ++x) {
            plot(image, x, 20 + line * 20);
            plot(image, x, 21 + line * 20);
        }
    }
    const double theta = -35.0 * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(theta);
    const double sn = std::sin(theta);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const double dx = x - 70.0;
            const double dy = y - 70.0;
            const double lx = (dx * cs + dy * sn) / 13.2;
            const double ly = (-dx * sn + dy * cs) / 7.92;
            if (lx * lx + ly * ly <= 1.0) {
                plot(image, x, y);
            }
        }
    }
    return image;
}

skeleton::MeasureInput staff_input() {
    skeleton::MeasureInput input;
    input.index = 5;
    input.deg = 20.0f;
    input.image = staff_image();
    input.staff_lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
    return input;
}

skeleton::MeasureInput tab_input() {
    skeleton::MeasureInput input;
    input.index = 6;
    input.deg = 20.0f;
    input.image = white_image(160, 120);
    input.tab_lines = {20.0f, 40.0f, 60.0f, 80.0f};
    return input;
}

// 同一契约字段装在 MeasureCrop 上并把 view-only 字段填成非默认值；投影后必须等价。
skeleton::MeasureCrop as_crop(const skeleton::MeasureInput& input) {
    skeleton::MeasureCrop crop;
    crop.index = input.index;
    crop.deg = input.deg;
    crop.image = input.image;
    crop.staff_image = input.staff_image;
    crop.tab_image = input.tab_image;
    crop.slide_margin_left = input.slide_margin_left;
    crop.slide_margin_right = input.slide_margin_right;
    crop.staff_local_box = input.staff_local_box;
    crop.tab_local_box = input.tab_local_box;
    crop.staff_lines = input.staff_lines;
    crop.tab_lines = input.tab_lines;
    crop.rows = input.rows;
    crop.glyph_exclusions = input.glyph_exclusions;
    crop.multi_rest_count = input.multi_rest_count;
    crop.time_beats = input.time_beats;
    crop.time_beat_type = input.time_beat_type;
    crop.time_source = input.time_source;
    crop.page = 9;
    crop.system = 7;
    crop.printed = 42;
    crop.header_clipped = true;
    crop.tab_box = common::Rect{11, 13, 37, 41};
    return crop;
}

skeleton::MeasureInput projected(const skeleton::MeasureInput& input) {
    return skeleton::measure_crop_input(as_crop(input));
}

template <typename T> std::string json_of(const T& data) {
    return common::write_json_string(measure::to_json(data));
}

template <typename T>
void check_projected_equal(const measure::Result<T>& a, const measure::Result<T>& b) {
    REQUIRE(a.ok());
    REQUIRE(b.ok());
    CHECK(json_of(a.value()) == json_of(b.value()));
}

template <typename T> void check_same_json(const T& a, const T& b) {
    CHECK(json_of(a) == json_of(b));
}

fs::path source_root() {
    fs::path path(__FILE__); // <root>/src/measure/tests/seam/measure_input_seam_test.cpp
    for (int i = 0; i < 5; ++i) {
        path = path.parent_path();
    }
    return fs::is_directory(path / "src" / "measure") ? path : aiaomr::measure::test::repo_root();
}

} // namespace

TEST_CASE("A12-2 seam: 四个 reader 只消费 MeasureInput，view-only 字段变化无影响",
          "[measure][seam][contract]") {
    measure::MeasureContext tab_context{4};
    const skeleton::MeasureInput tab = tab_input();
    const auto tab_a = measure::read_measure(tab, tab_context, measure::ReadOptions{});
    const auto tab_b = measure::read_measure(projected(tab), tab_context, measure::ReadOptions{});
    check_projected_equal(tab_a, tab_b);
    REQUIRE(tab_a.value().abstain.has_value());
    CHECK(tab_a.value().abstain->reason == "blank_crop");

    const skeleton::MeasureInput staff = staff_input();
    const auto sym_a = measure::read_staff_symbols(staff, measure::StaffSymbolOptions{});
    const auto sym_b = measure::read_staff_symbols(projected(staff), measure::StaffSymbolOptions{});
    check_projected_equal(sym_a, sym_b);
    REQUIRE_FALSE(sym_a.value().noteheads.empty());

    measure::MeasureData tab_data;
    const auto rests_a =
        measure::read_rests(staff, tab_data, measure::RestOptions{}, &sym_a.value());
    const auto rests_b =
        measure::read_rests(projected(staff), tab_data, measure::RestOptions{}, &sym_a.value());
    check_projected_equal(rests_a, rests_b);
    measure::RestData rests;
    rests.index = staff.index;
    const auto audit_a =
        measure::audit_measure(staff, tab_data, rests, sym_a.value(), measure::AuditOptions{});
    const auto audit_b = measure::audit_measure(projected(staff), tab_data, rests, sym_a.value(),
                                                measure::AuditOptions{});
    check_projected_equal(audit_a, audit_b);
}

TEST_CASE("A12-2 seam: read_staff_cells/read_measure_cells 层内投影后与直接 reader 同源",
          "[measure][seam][cells]") {
    skeleton::MeasureCrop crop = as_crop(staff_input());
    crop.tab_lines.clear();
    crop.staff_local_box = common::Rect{0, 0, crop.image.width, crop.image.height};
    crop.staff_image = crop.image;
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 0; // 无 TAB 行：read_measure_cells 走 tab_row_missing 分支。
    skeleton.measures = {crop};

    const auto stage = measure::read_staff_cells(skeleton);
    const skeleton::MeasureInput direct = skeleton::measure_crop_input(crop);
    const auto manual = measure::read_staff_symbols(direct, measure::StaffSymbolOptions{});
    REQUIRE(stage.ok());
    REQUIRE(manual.ok());
    REQUIRE(stage.value().symbols.size() == 1);
    CHECK(json_of(stage.value().symbols.front()) == json_of(manual.value()));
    REQUIRE_FALSE(manual.value().noteheads.empty());

    measure::MeasureCellsOptions options;
    options.run_audit = true;
    const auto cells = measure::read_measure_cells(skeleton, {}, options, stage.value().symbols);
    REQUIRE(cells.ok());
    REQUIRE(cells.value().cells.size() == 1);
    const measure::MeasureCell& cell = cells.value().cells.front();
    REQUIRE(cell.measure.has_value());
    REQUIRE(cell.rests.has_value());
    REQUIRE(cell.audit.has_value());
    REQUIRE(cell.measure->warnings.size() == 1);
    CHECK(cell.measure->warnings.front().code == "tab_row_missing");
    const auto rests = measure::read_rests(direct, *cell.measure, measure::RestOptions{},
                                           &stage.value().symbols.front());
    const auto audit = measure::audit_measure(
        direct, *cell.measure, *cell.rests, stage.value().symbols.front(), measure::AuditOptions{});
    REQUIRE(rests.ok());
    REQUIRE(audit.ok());
    check_same_json(*cell.rests, rests.value());
    check_same_json(*cell.audit, audit.value());

    skeleton::SkeletonResult tab_skeleton;
    tab_skeleton.meta.string_count = 4;
    tab_skeleton.measures = {as_crop(tab_input())};
    const auto tab_cells = measure::read_measure_cells(tab_skeleton, {}, {});
    REQUIRE(tab_cells.ok());
    REQUIRE(tab_cells.value().cells.size() == 1);
    const measure::MeasureCell& tab_cell = tab_cells.value().cells.front();
    REQUIRE(tab_cell.measure.has_value());
    CHECK(tab_cell.measure->abstain.has_value());
    CHECK(tab_cell.measure->abstain->reason == "blank_crop");
    measure::MeasureContext tab_context{4};
    const auto tab = measure::read_measure(skeleton::measure_crop_input(tab_skeleton.measures[0]),
                                           tab_context, measure::ReadOptions{});
    REQUIRE(tab.ok());
    check_same_json(*tab_cell.measure, tab.value());
}

TEST_CASE("A12-2 seam: measure 生产代码零 MeasureCrop，投影入口仅 api/cells.cpp",
          "[measure][seam][contract]") {
    const fs::path root = source_root();
    int files = 0;
    bool cells_projection = false;
    std::vector<std::string> offenders;
    for (const fs::directory_entry& entry :
         fs::recursive_directory_iterator(root / "src" / "measure")) {
        const fs::path path = entry.path();
        const std::string ext = path.extension().string();
        if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".hpp")) {
            continue;
        }
        const std::string rel = path.lexically_relative(root).generic_string();
        if (rel.rfind("src/measure/tests/", 0) == 0) {
            continue;
        }
        ++files;
        std::ifstream stream(path);
        const std::string body((std::istreambuf_iterator<char>(stream)),
                               std::istreambuf_iterator<char>());
        if (body.find("MeasureCrop") != std::string::npos) {
            offenders.push_back(rel);
        }
        if (body.find("measure_crop_input") != std::string::npos ||
            body.find("measure_neighbor") != std::string::npos) {
            if (rel == "src/measure/api/cells.cpp") {
                cells_projection = true;
            } else {
                offenders.push_back(rel + " (projection helper outside api/cells.cpp)");
            }
        }
    }
    CHECK(files > 30);
    CHECK(cells_projection);
    std::string joined;
    for (const std::string& item : offenders) {
        joined += item + " ";
    }
    INFO("offenders: " << joined);
    CHECK(offenders.empty());
}
