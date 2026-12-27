// 跨小节 tie：相邻两格 staff 图拼接后补检，结果挂到右格（tie_in 所在小节）。
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

namespace {

constexpr int kCellWidth = 100;
constexpr int kCellHeight = 130;
constexpr double kDeg = 20.0;
const std::vector<float> kStaffLines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};

std::vector<float> staff_lines_with_offset(int offset) {
    std::vector<float> lines;
    lines.reserve(kStaffLines.size());
    for (const float line : kStaffLines) {
        lines.push_back(line + static_cast<float>(offset));
    }
    return lines;
}

// 左右两格的 staff 图：谱线 + 一个符头 + 一条跨格弧（弧跨 x=100 的格边界）。
// y_shift 把谱线与弧整体下移，用来构造相邻 staff 行的纵向错位。
common::Image make_cell_image(int head_x, int head_y, bool draw_left, bool draw_right,
                              int y_shift = 0, int height = kCellHeight) {
    common::Image image;
    image.width = kCellWidth;
    image.height = height;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(kCellWidth) * static_cast<std::size_t>(height) * 3,
                        255);
    const auto put = [&image](int x, int y) {
        if (x < 0 || x >= kCellWidth || y < 0 || y >= image.height) {
            return;
        }
        uint8_t* pixel = image.pixel(x, y);
        pixel[0] = 0;
        pixel[1] = 0;
        pixel[2] = 0;
    };
    for (const float line : kStaffLines) {
        const int y = static_cast<int>(std::lround(line)) + y_shift;
        for (int x = 0; x < kCellWidth; ++x) {
            put(x, y);
        }
    }
    for (int y = head_y - 5; y <= head_y + 5; ++y) {
        for (int x = head_x - 7; x <= head_x + 7; ++x) {
            const double dx = static_cast<double>(x - head_x) / 7.0;
            const double dy = static_cast<double>(y - head_y) / 5.0;
            if (dx * dx + dy * dy <= 1.0) {
                put(x, y);
            }
        }
    }
    // 弧：全局 x 跨度 60..140（左格 60..99、右格 0..40），跨 x=100 的格边界；
    // 两端在 y=72+y_shift，中间上拱 6px（约 0.3deg），两端各贴一个符头。
    for (int x = 0; x < kCellWidth; ++x) {
        const double global_x = draw_left ? static_cast<double>(x) : kCellWidth + x;
        if (global_x < 60.0 || global_x > 140.0) {
            continue;
        }
        const double t = (global_x - 60.0) / 80.0;
        const double y =
            72.0 + static_cast<double>(y_shift) - 6.0 * std::sin(3.14159265358979323846 * t);
        put(x, static_cast<int>(std::lround(y)));
        put(x, static_cast<int>(std::lround(y)) + 1);
    }
    return image;
}

measure::NoteHead make_head(float cx, float cy) {
    measure::NoteHead head;
    head.cx = cx;
    head.cy = cy;
    head.box = common::Rect{static_cast<int>(cx) - 8, static_cast<int>(cy) - 6, 16, 12};
    head.line_index = 3;
    head.space_index = -1;
    head.position = measure::NoteHeadPosition::kOnLine;
    head.fill = measure::NoteHeadFill::kFilled;
    head.width_deg = 1.0f;
    head.height_deg = 0.7f;
    return head;
}

// 单格：MeasureCrop 为几何数据，像素在 images（窗口里与 measures 一一对应）。
struct Cell {
    skeleton::MeasureCrop crop;
    skeleton::MeasureCropImages images;
};

Cell make_crop(const common::Image& image, int page, int system, int x, int index) {
    Cell cell;
    cell.crop.page = page;
    cell.crop.system = system;
    cell.crop.index = index;
    cell.crop.deg = kDeg;
    cell.images.image = image;
    cell.images.staff_image = image;
    cell.crop.staff_local_box = common::Rect{0, 0, image.width, image.height};
    cell.crop.box = common::Rect{x, 0, image.width, image.height};
    cell.crop.staff_lines = kStaffLines;
    return cell;
}

// A12-2：生产入口只收 MeasureInput/MeasureNeighbor 值类型；测试保留 MeasureCrop + 窗口图像
// 作为 skeleton 侧几何/像素来源，经 skeleton 公共投影后再传给 complete_cross_measure_connectors。
struct Projected {
    std::vector<skeleton::MeasureInput> inputs;
    std::vector<skeleton::MeasureNeighbor> neighbors;
};

Projected project(const std::vector<Cell>& cells) {
    Projected out;
    out.inputs.reserve(cells.size());
    for (const Cell& cell : cells) {
        out.inputs.push_back(skeleton::measure_crop_input(cell.crop, cell.images));
    }
    if (cells.size() > 1) {
        out.neighbors.reserve(cells.size() - 1);
        for (std::size_t index = 0; index + 1 < cells.size(); ++index) {
            out.neighbors.push_back(
                skeleton::measure_neighbor(cells[index].crop, cells[index + 1].crop));
        }
    }
    return out;
}

} // namespace

TEST_CASE("cross measure: 跨格 tie 挂到右格并换算局部坐标", "[measure][staff][cross]") {
    const common::Image left = make_cell_image(60, 100, true, false);
    const common::Image right = make_cell_image(40, 100, false, true);
    std::vector<Cell> cells = {make_crop(left, 0, 0, 0, 0), make_crop(right, 0, 0, kCellWidth, 1)};
    std::vector<measure::StaffSymbols> symbols(2);
    symbols[0].noteheads = {make_head(60.0f, 100.0f)};
    symbols[1].noteheads = {make_head(40.0f, 100.0f)};

    const Projected projected = project(cells);
    measure::complete_cross_measure_connectors(projected.inputs, projected.neighbors, symbols);

    REQUIRE(symbols[0].connectors.empty());
    REQUIRE(symbols[1].connectors.size() == 1);
    const measure::ConnectorMark& connector = symbols[1].connectors.front();
    CHECK(connector.kind == "tie");
    CHECK(connector.from_head == -1); // 左端不属于右格
    CHECK(connector.to_head == 0);
    CHECK(connector.box.x < kCellWidth);
    for (const common::PointF& point : connector.points) {
        CHECK(point.x < kCellWidth);
    }
}

TEST_CASE("cross measure: 不同系统的格不拼接", "[measure][staff][cross]") {
    const common::Image left = make_cell_image(60, 100, true, false);
    const common::Image right = make_cell_image(40, 100, false, true);
    std::vector<Cell> cells = {make_crop(left, 0, 0, 0, 0), make_crop(right, 0, 1, kCellWidth, 1)};
    std::vector<measure::StaffSymbols> symbols(2);
    symbols[0].noteheads = {make_head(60.0f, 100.0f)};
    symbols[1].noteheads = {make_head(40.0f, 100.0f)};

    const Projected projected = project(cells);
    measure::complete_cross_measure_connectors(projected.inputs, projected.neighbors, symbols);

    CHECK(symbols[0].connectors.empty());
    CHECK(symbols[1].connectors.empty());
}

TEST_CASE("cross measure: 相邻 staff 行纵向错位时按 dy 对齐拼接", "[measure][staff][cross]") {
    // 相邻两格 staff 行可以在格内不同纵向偏移：一格下移 10px 时 dy = ±10，拼接要把高的一格
    // 抬 top_pad、另一格落到 right_top，弧在拼接图帧里才连得上；左右高度不同时拼接高度取
    // 两者对齐后的较大值。右格走 local_box 现裁路径。
    const auto check_shift = [](int left_shift, int right_shift, int left_height,
                                int right_height) {
        INFO("left_shift=" << left_shift << " right_shift=" << right_shift
                           << " left_height=" << left_height << " right_height=" << right_height);
        const common::Image left =
            make_cell_image(60, 100 + left_shift, true, false, left_shift, left_height);
        const common::Image right =
            make_cell_image(40, 100 + right_shift, false, true, right_shift, right_height);
        std::vector<Cell> cells = {make_crop(left, 0, 0, 0, 0),
                                   make_crop(right, 0, 0, kCellWidth, 1)};
        cells[0].crop.staff_lines = staff_lines_with_offset(left_shift);
        cells[1].crop.staff_lines = staff_lines_with_offset(right_shift);
        cells[1].images.staff_image = {};
        std::vector<measure::StaffSymbols> symbols(2);
        symbols[0].noteheads = {make_head(60.0f, static_cast<float>(100 + left_shift))};
        symbols[1].noteheads = {make_head(40.0f, static_cast<float>(100 + right_shift))};

        const Projected projected = project(cells);
        measure::complete_cross_measure_connectors(projected.inputs, projected.neighbors, symbols);

        REQUIRE(symbols[0].connectors.empty());
        REQUIRE(symbols[1].connectors.size() == 1);
        const measure::ConnectorMark& connector = symbols[1].connectors.front();
        CHECK(connector.kind == "tie");
        CHECK(connector.from_head == -1);
        CHECK(connector.to_head == 0);
        // 坐标换回右格 staff 图帧（弧在右格内 y≈72）。
        CHECK(connector.box.y >= 0);
        CHECK(connector.box.y + connector.box.height <= right_height);
    };
    check_shift(0, 10, kCellHeight, kCellHeight);      // dy=-10：左格抬 top_pad
    check_shift(10, 0, kCellHeight, kCellHeight);      // dy=+10：右格落 right_top
    check_shift(0, 10, kCellHeight, kCellHeight + 20); // 右格更高，拼接高度取右格
    check_shift(10, 0, kCellHeight + 20, kCellHeight); // 左格更高，拼接高度取左格
}
