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

// 左右两格的 staff 图：谱线 + 一个符头 + 一条跨格弧（弧跨 x=100 的格边界）。
common::Image make_cell_image(int head_x, int head_y, bool draw_left, bool draw_right) {
    common::Image image;
    image.width = kCellWidth;
    image.height = kCellHeight;
    image.channels = 3;
    image.pixels.assign(static_cast<std::size_t>(kCellWidth) * kCellHeight * 3, 255);
    const auto put = [&image](int x, int y) {
        if (x < 0 || x >= kCellWidth || y < 0 || y >= kCellHeight) {
            return;
        }
        uint8_t* pixel = image.pixel(x, y);
        pixel[0] = 0;
        pixel[1] = 0;
        pixel[2] = 0;
    };
    for (const float line : kStaffLines) {
        const int y = static_cast<int>(std::lround(line));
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
    // 两端在 y=72，中间上拱 6px（约 0.3deg），两端各贴一个符头。
    for (int x = 0; x < kCellWidth; ++x) {
        const double global_x = draw_left ? static_cast<double>(x) : kCellWidth + x;
        if (global_x < 60.0 || global_x > 140.0) {
            continue;
        }
        const double t = (global_x - 60.0) / 80.0;
        const double y = 72.0 - 6.0 * std::sin(3.14159265358979323846 * t);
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

skeleton::MeasureCrop make_crop(const common::Image& image, int page, int system, int x,
                                int index) {
    skeleton::MeasureCrop crop;
    crop.page = page;
    crop.system = system;
    crop.index = index;
    crop.deg = kDeg;
    crop.image = image;
    crop.staff_image = image;
    crop.staff_local_box = common::Rect{0, 0, image.width, image.height};
    crop.box = common::Rect{x, 0, image.width, image.height};
    crop.staff_lines = kStaffLines;
    return crop;
}

std::vector<measure::StaffSymbols> make_symbol_pair() {
    std::vector<measure::StaffSymbols> symbols(2);
    symbols[0].noteheads = {make_head(60.0f, 100.0f)};
    symbols[1].noteheads = {make_head(40.0f, 100.0f)};
    return symbols;
}

// A12-2：生产入口只收 MeasureInput/MeasureNeighbor 值类型；测试保留 MeasureCrop 作为
// skeleton 侧几何来源，经 skeleton 公共投影后再传给 complete_cross_measure_connectors。
struct Projected {
    std::vector<skeleton::MeasureInput> inputs;
    std::vector<skeleton::MeasureNeighbor> neighbors;
};

Projected project(const std::vector<skeleton::MeasureCrop>& crops) {
    Projected out;
    out.inputs.reserve(crops.size());
    for (const skeleton::MeasureCrop& crop : crops) {
        out.inputs.push_back(skeleton::measure_crop_input(crop));
    }
    if (crops.size() > 1) {
        out.neighbors.reserve(crops.size() - 1);
        for (std::size_t index = 0; index + 1 < crops.size(); ++index) {
            out.neighbors.push_back(skeleton::measure_neighbor(crops[index], crops[index + 1]));
        }
    }
    return out;
}

} // namespace

TEST_CASE("cross measure: 跨格 tie 挂到右格并换算局部坐标", "[measure][staff][cross]") {
    const common::Image left = make_cell_image(60, 100, true, false);
    const common::Image right = make_cell_image(40, 100, false, true);
    std::vector<skeleton::MeasureCrop> crops = {make_crop(left, 0, 0, 0, 0),
                                                make_crop(right, 0, 0, kCellWidth, 1)};
    std::vector<measure::StaffSymbols> symbols(2);
    symbols[0].noteheads = {make_head(60.0f, 100.0f)};
    symbols[1].noteheads = {make_head(40.0f, 100.0f)};

    const Projected projected = project(crops);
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
    std::vector<skeleton::MeasureCrop> crops = {make_crop(left, 0, 0, 0, 0),
                                                make_crop(right, 0, 1, kCellWidth, 1)};
    std::vector<measure::StaffSymbols> symbols(2);
    symbols[0].noteheads = {make_head(60.0f, 100.0f)};
    symbols[1].noteheads = {make_head(40.0f, 100.0f)};

    const Projected projected = project(crops);
    measure::complete_cross_measure_connectors(projected.inputs, projected.neighbors, symbols);

    CHECK(symbols[0].connectors.empty());
    CHECK(symbols[1].connectors.empty());
}

TEST_CASE("cross measure: 相邻对几何边界（A4 skeleton 投影，数值不变）",
          "[measure][staff][cross]") {
    const common::Image left = make_cell_image(60, 100, true, false);
    const common::Image right = make_cell_image(40, 100, false, true);

    const auto run = [&](const skeleton::MeasureCrop& right_crop,
                         std::vector<measure::StaffSymbols>& symbols) {
        std::vector<skeleton::MeasureCrop> crops = {make_crop(left, 0, 0, 0, 0), right_crop};
        symbols = make_symbol_pair();
        const Projected projected = project(crops);
        measure::complete_cross_measure_connectors(projected.inputs, projected.neighbors, symbols);
    };

    SECTION("横向 gap = 1.2deg 容差（24px@20deg）→ 拼接") {
        skeleton::MeasureCrop right_crop = make_crop(right, 0, 0, 124, 1);
        std::vector<measure::StaffSymbols> symbols;
        run(right_crop, symbols);
        CHECK(symbols[1].connectors.size() == 1);
    }
    SECTION("横向 gap 超容差 1px（25px）→ 不拼接") {
        skeleton::MeasureCrop right_crop = make_crop(right, 0, 0, 125, 1);
        std::vector<measure::StaffSymbols> symbols;
        run(right_crop, symbols);
        CHECK(symbols[1].connectors.empty());
    }
    SECTION("允许 2px 边界重叠（gap=-2）→ 拼接") {
        skeleton::MeasureCrop right_crop = make_crop(right, 0, 0, 98, 1);
        std::vector<measure::StaffSymbols> symbols;
        run(right_crop, symbols);
        CHECK(symbols[1].connectors.size() == 1);
    }
    SECTION("边界重叠 3px（gap=-3）→ 不拼接") {
        skeleton::MeasureCrop right_crop = make_crop(right, 0, 0, 97, 1);
        std::vector<measure::StaffSymbols> symbols;
        run(right_crop, symbols);
        CHECK(symbols[1].connectors.empty());
    }
    SECTION("不同 page（同 system）→ 不拼接") {
        skeleton::MeasureCrop right_crop = make_crop(right, 1, 0, kCellWidth, 1);
        std::vector<measure::StaffSymbols> symbols;
        run(right_crop, symbols);
        CHECK(symbols[1].connectors.empty());
    }
    SECTION("纵向重叠刚好半高（65px）→ 拼接") {
        skeleton::MeasureCrop right_crop = make_crop(right, 0, 0, kCellWidth, 1);
        right_crop.box = common::Rect{kCellWidth, kCellHeight / 2, kCellWidth, kCellHeight};
        std::vector<measure::StaffSymbols> symbols;
        run(right_crop, symbols);
        CHECK(symbols[1].connectors.size() == 1);
    }
    SECTION("纵向重叠不足半高（64px）→ 不拼接") {
        skeleton::MeasureCrop right_crop = make_crop(right, 0, 0, kCellWidth, 1);
        right_crop.box = common::Rect{kCellWidth, kCellHeight / 2 + 1, kCellWidth, kCellHeight};
        std::vector<measure::StaffSymbols> symbols;
        run(right_crop, symbols);
        CHECK(symbols[1].connectors.empty());
    }
}
