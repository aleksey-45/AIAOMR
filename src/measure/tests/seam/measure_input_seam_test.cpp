// A12-2 输入契约 seam：measure 四个 reader 只收 skeleton::MeasureInput；阶段编排在 measure 层
// 内从 skeleton 投影 MeasureInput/MeasureNeighbor；measure 生产代码不再 include/读取
// MeasureCrop（仅 api/cells.cpp 的投影入口）。页面/全局视图字段变化不得影响任何 reader 输出。
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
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

// 合成小带（不是页面样本）：5 条谱线 + 1 个实心符头（与 test_measure_cells 同参数），
// 仅用于驱动 measure 输入 seam。
common::Image staff_image() {
    common::Image image = white_image(280, 150);
    const int top = 20;
    for (int line = 0; line < 5; ++line) {
        const int y = top + line * 20;
        for (int x = 0; x < image.width; ++x) {
            plot(image, x, y);
            plot(image, x, y + 1);
        }
    }
    const double cx = 70.0;
    const double cy = 70.0;
    const double a = 0.66 * 20.0;
    const double b = 0.66 * 20.0 * 0.6;
    const double theta = -35.0 * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(theta);
    const double sn = std::sin(theta);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const double dx = x - cx;
            const double dy = y - cy;
            const double lx = (dx * cs + dy * sn) / a;
            const double ly = (-dx * sn + dy * cs) / b;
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

// 同一个 MeasureInput 契约字段装在 MeasureCrop 上，并把所有 view-only 字段填成非默认值；
// 投影后必须与直接构造的 MeasureInput 等价。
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
    // 页面/全局 view-only 字段：measure reader 不得读取它们。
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

std::string json_of(const measure::MeasureData& data) {
    return common::write_json_string(measure::to_json(data));
}

std::string json_of(const measure::RestData& data) {
    return common::write_json_string(measure::to_json(data));
}

std::string json_of(const measure::StaffSymbols& data) {
    return common::write_json_string(measure::to_json(data));
}

std::string json_of(const measure::CoverageAudit& data) {
    return common::write_json_string(measure::to_json(data));
}

fs::path source_root() {
    // __FILE__ = <root>/src/measure/tests/seam/measure_input_seam_test.cpp
    fs::path path = fs::path(__FILE__);
    for (int i = 0; i < 5; ++i) {
        path = path.parent_path();
    }
    if (fs::is_directory(path / "src" / "measure")) {
        return path;
    }
    return aiaomr::measure::test::repo_root();
}

bool under_tests(const fs::path& path) {
    for (const fs::path& part : path) {
        if (part == "tests") {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("A12-2 seam: 四个 reader 只消费 MeasureInput，view-only 字段变化无影响",
          "[measure][seam][contract]") {
    // read_measure：TAB 输入走 MeasureInput.image/tab_lines；空白裁片 abstain 语义不变。
    {
        const skeleton::MeasureInput direct = tab_input();
        measure::MeasureContext context;
        context.strings = 4;
        const auto a = measure::read_measure(direct, context, measure::ReadOptions{});
        const auto b = measure::read_measure(projected(direct), context, measure::ReadOptions{});
        REQUIRE(a.ok());
        REQUIRE(b.ok());
        CHECK(json_of(a.value()) == json_of(b.value()));
        REQUIRE(a.value().abstain.has_value());
        CHECK(a.value().abstain->reason == "blank_crop");
    }
    // read_staff_symbols：直接 MeasureInput 与从带 view-only 字段的 MeasureCrop 投影一致。
    const skeleton::MeasureInput staff = staff_input();
    measure::StaffSymbols symbols;
    {
        const auto a = measure::read_staff_symbols(staff, measure::StaffSymbolOptions{});
        const auto b = measure::read_staff_symbols(projected(staff), measure::StaffSymbolOptions{});
        REQUIRE(a.ok());
        REQUIRE(b.ok());
        CHECK(json_of(a.value()) == json_of(b.value()));
        REQUIRE_FALSE(a.value().noteheads.empty());
        symbols = a.value();
    }
    // read_rests：直接收 MeasureInput；与投影输入一致。
    {
        measure::MeasureData tab;
        const auto a = measure::read_rests(staff, tab, measure::RestOptions{}, &symbols);
        const auto b = measure::read_rests(projected(staff), tab, measure::RestOptions{}, &symbols);
        REQUIRE(a.ok());
        REQUIRE(b.ok());
        CHECK(json_of(a.value()) == json_of(b.value()));
    }
    // audit_measure：直接收 MeasureInput；黑框/页信息不进入 mask。
    {
        measure::MeasureData data;
        data.index = staff.index;
        measure::RestData rests;
        rests.index = staff.index;
        const auto a = measure::audit_measure(staff, data, rests, symbols, measure::AuditOptions{});
        const auto b =
            measure::audit_measure(projected(staff), data, rests, symbols, measure::AuditOptions{});
        REQUIRE(a.ok());
        REQUIRE(b.ok());
        CHECK(json_of(a.value()) == json_of(b.value()));
    }
}

TEST_CASE("A12-2 seam: read_measure_cells/read_staff_cells 层内投影后与直接 reader 同源",
          "[measure][seam][cells]") {
    // staff 路径：skeleton -> read_staff_cells -> 与直接 read_staff_symbols(投影) 同源。
    skeleton::MeasureCrop crop = as_crop(staff_input());
    crop.tab_lines.clear();
    crop.staff_local_box = common::Rect{0, 0, crop.image.width, crop.image.height};
    crop.staff_image = crop.image;
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 0; // 无 TAB 行：read_measure_cells 走 tab_row_missing 分支。
    skeleton.measures = {crop};

    const auto stage = measure::read_staff_cells(skeleton);
    REQUIRE(stage.ok());
    REQUIRE(stage.value().symbols.size() == 1);
    const skeleton::MeasureInput direct = skeleton::measure_crop_input(crop);
    const auto manual = measure::read_staff_symbols(direct, measure::StaffSymbolOptions{});
    REQUIRE(manual.ok());
    CHECK(json_of(stage.value().symbols.front()) == json_of(manual.value()));
    REQUIRE_FALSE(manual.value().noteheads.empty());

    // read_measure_cells：无 TAB 行分支 + rests/audit 调度；逐子结果与直接 reader 同源。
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
    REQUIRE(rests.ok());
    CHECK(json_of(*cell.rests) == json_of(rests.value()));
    const auto audit = measure::audit_measure(
        direct, *cell.measure, *cell.rests, stage.value().symbols.front(), measure::AuditOptions{});
    REQUIRE(audit.ok());
    CHECK(json_of(*cell.audit) == json_of(audit.value()));

    // TAB 路径：skeleton -> read_measure_cells -> read_measure(MeasureInput) 与直接调用同源。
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
    measure::MeasureContext context;
    context.strings = 4;
    const auto tab = measure::read_measure(skeleton::measure_crop_input(tab_skeleton.measures[0]),
                                           context, measure::ReadOptions{});
    REQUIRE(tab.ok());
    CHECK(json_of(*tab_cell.measure) == json_of(tab.value()));
}

TEST_CASE("A12-2 seam: measure 生产代码零 MeasureCrop，投影入口仅 api/cells.cpp",
          "[measure][seam][contract]") {
    const fs::path root = source_root();
    REQUIRE(fs::is_directory(root / "src" / "measure"));
    int files = 0;
    bool cells_projection = false;
    std::vector<std::string> offenders;
    for (const fs::directory_entry& entry :
         fs::recursive_directory_iterator(root / "src" / "measure")) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const fs::path path = entry.path();
        const std::string ext = path.extension().string();
        if ((ext != ".cpp" && ext != ".hpp") || under_tests(path)) {
            continue;
        }
        ++files;
        std::ifstream stream(path);
        std::ostringstream text;
        text << stream.rdbuf();
        const std::string body = text.str();
        const std::string rel = path.lexically_relative(root).generic_string();
        // 生产代码不再出现 MeasureCrop 类型（含 cells.cpp；投影入口只需调 skeleton helper）。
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
