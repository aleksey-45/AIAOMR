// 训练候选导出与闷音小 X 候选入口回归（0-9 + X 统一数据集）：
// kSmallX/kDigit7/kDigit5 位图取自 P/guitar/plan_b 第 19 格 alphaTab 渲染真实连通域 mask。
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/measure/training_export.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

namespace {

const std::vector<std::string> kSmallX = {
    ".####...........#####", ".#####.........#####.", "..#####........#####.",
    "..#####.......#####..", "...#####.....#####...", "....#####....####....",
    "....#####...#####....", ".....#####.#####.....", "......#########......",
    ".......#######.......", ".......#######.......", "........#####........",
    "........######.......", ".......#######.......", "......#########......",
    "......####.#####.....", ".....#####..####.....", "....#####...#####....",
    "...#####.....#####...", "...####.......#####..", "..#####.......#####..",
    ".#####.........#####.", ".#####..........#####", "#####...........#####"};

const std::vector<std::string> kDigit7 = {
    ".####################.", "######################", "######################",
    "######################", "................#####.", "................#####.",
    "...............#####..", "..............#####...", "..............####....",
    ".............#####....", "............#####.....", "............####......",
    "...........#####......", "...........####.......", "..........#####.......",
    "..........####........", ".........#####........", ".........####.........",
    "........#####.........", "........#####.........", "........####..........",
    ".......#####..........", ".......####...........", ".......####...........",
    ".......####...........", "......#####...........", "......####............",
    "......####............", "......####............", "......####............",
    ".....#####............", ".....#####............", ".....####............."};

const std::vector<std::string> kDigit5 = {
    "....#################.", "....#################.", "....#################.",
    "....#################.", "...####...............", "...####...............",
    "...####...............", "...####...............", "...####...............",
    "..####................", "..####................", "..####...######.......",
    "..###############.....", "..#################...", ".###################..",
    ".######........######.", ".#####..........#####.", "...##............#####",
    ".................#####", "..................####", "..................####",
    "..................####", "..................####", "..................####",
    ".####.............####", "#####............#####", ".####............####.",
    ".#####..........#####.", ".######........#####..", "..######......######..",
    "...################...", "....##############....", "......##########......",
    ".........####........."};

std::vector<float> lines43() {
    return {20.0f, 63.0f, 106.0f, 149.0f};
}

void paint_canvas_pixel(common::Image& image, int x, int y, uint8_t value) {
    if (x >= 0 && y >= 0 && x < image.width && y < image.height) {
        image.row(y)[x] = value;
    }
}

void paint_lines(common::Image& image, const std::vector<std::pair<int, int>>& gaps) {
    for (const float line : lines43()) {
        const int y = static_cast<int>(line);
        for (int x = 8; x < image.width - 8; ++x) {
            bool in_gap = false;
            for (const auto& gap : gaps) {
                if (x >= gap.first && x <= gap.second)
                    in_gap = true;
            }
            if (!in_gap)
                paint_canvas_pixel(image, x, y, 30);
        }
    }
}

void draw_bitmap(common::Image& image, int x0, int y0, const std::vector<std::string>& rows) {
    for (std::size_t y = 0; y < rows.size(); ++y) {
        for (std::size_t x = 0; x < rows[y].size(); ++x) {
            if (rows[y][x] == '#')
                paint_canvas_pixel(image, x0 + static_cast<int>(x), y0 + static_cast<int>(y), 30);
        }
    }
}

common::Image tab_sample_image() {
    common::Image image;
    image.width = 320;
    image.height = 190;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(image.width) * image.height, 245);
    paint_lines(image, {{52, 90}, {152, 190}, {232, 272}});
    draw_bitmap(image, 60, 47, kDigit7);
    draw_bitmap(image, 160, 94, kSmallX);
    draw_bitmap(image, 240, 3, kDigit5);
    return image;
}

skeleton::MeasureInput make_input(const common::Image& image, int index = 7) {
    skeleton::MeasureInput crop;
    crop.index = index;
    crop.image = image;
    crop.deg = 28.0f;
    crop.tab_lines = lines43();
    return crop;
}

std::string read_file_bytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

TEST_CASE("tab candidates: small alphaTab x on broken string line enters classifier as mute",
          "[measure][tab][mute][dataset]") {
    const common::Image image = tab_sample_image();
    const skeleton::MeasureInput crop = make_input(image);
    const measure::MeasureContext context{/*strings=*/4, /*time_beats=*/4, /*time_beat_type=*/4};
    const auto read = measure::read_measure(crop, context, measure::ReadOptions{});
    REQUIRE(read);
    int mute_evidence = 0;
    common::Rect mute_box;
    for (const measure::Evidence& ev : read.value().evidence) {
        if (ev.kind == "tab_mute") {
            ++mute_evidence;
            mute_box = ev.box;
            CHECK(ev.label == "X");
        }
    }
    REQUIRE(mute_evidence == 1);
    CHECK(mute_box.x == 160);
    CHECK(mute_box.y == 94);
    CHECK(mute_box.width == 21);
    CHECK(mute_box.height == 24);
    bool has_mute_note = false;
    for (const measure::TabColumn& col : read.value().columns) {
        for (const measure::TabNote& note : col.notes) {
            if (note.mute) {
                has_mute_note = true;
                CHECK(note.string == 2);
            }
        }
    }
    CHECK(has_mute_note);
}

TEST_CASE("training export: exports non-paren digit and small-x candidates with exact mask PNGs",
          "[measure][tab][dataset]") {
    const fs::path root = measure::test::make_temp_dir("training_export");
    const common::Image image = tab_sample_image();
    skeleton::ScoreMeta meta;
    meta.string_count = 4;
    skeleton::MeasureCrop m;
    m.index = 7;
    m.deg = 28.0f;
    m.time_beats = 4;
    m.time_beat_type = 4;
    m.tab_lines = lines43();
    skeleton::MeasureCropWindow window;
    window.measures = {m};
    window.images.resize(1);
    window.images[0].image = image;
    window.images[0].tab_image = image;

    SECTION("default options write nothing to disk") {
        measure::MeasureCellsOptions options;
        const auto res = measure::read_measure_cells(meta, window, {}, options);
        REQUIRE(res);
        CHECK(fs::is_empty(root));
    }

    SECTION("exports all three glyphs with exact bbox, string and binary mask PNG, deterministic") {
        measure::MeasureCellsOptions options;
        options.training_dump_dir = root / "exp1";
        const std::vector<measure::MeasureCellInput> inputs = {{4, 4, 1}};
        REQUIRE(measure::read_measure_cells(meta, window, inputs, options));

        const fs::path json1 = options.training_dump_dir / "cells/cell_7.json";
        const auto parsed = common::parse_json_file(json1);
        REQUIRE(parsed);
        const common::Json j = parsed.value();
        CHECK(j.at("schema_version") == 3);
        CHECK(j.at("cell_index") == 7);
        CHECK(j.at("coord_space") == "tab_input");
        CHECK(j.at("bbox_format") == "[x, y, x1, y1]");
        CHECK(j.at("candidate_count") == 3);
        REQUIRE(j.at("candidates").size() == 3);

        const common::Json* x_item = nullptr;
        for (const auto& item : j.at("candidates")) {
            CHECK_FALSE(item.contains("label"));
            CHECK_FALSE(item.contains("fret"));
            CHECK_FALSE(item.contains("value"));
            CHECK(item.at("source") == "tab");
            CHECK(item.at("source_group") == "tab");
            if (item.at("height").get<int>() == 24)
                x_item = &item;
        }
        REQUIRE(x_item != nullptr);
        CHECK(x_item->at("width") == 21);
        CHECK(x_item->at("bbox") == common::Json::array({160, 94, 181, 118}));
        CHECK(x_item->at("tab_line_index") == 2);
        CHECK(x_item->at("string") == 2);

        const fs::path mask_rel = x_item->at("mask_path").get<std::string>();
        const auto decoded = common::decode_image(options.training_dump_dir / mask_rel);
        REQUIRE(decoded);
        const common::Image mi = decoded.value();
        REQUIRE(mi.width == 21);
        REQUIRE(mi.height == 24);
        for (int y = 0; y < 24; ++y) {
            for (int x = 0; x < 21; ++x) {
                const uint8_t expected = kSmallX[y][x] == '#' ? 255 : 0;
                CHECK(mi.pixel(x, y)[0] == expected);
            }
        }

        // 上下文裁剪：坐标包含候选 bbox、尺寸自洽、来自 tab_input 灰度图且包含墨迹
        const auto cbox = x_item->at("context_bbox");
        const int cx0 = cbox.at(0).get<int>();
        const int cy0 = cbox.at(1).get<int>();
        const int cx1 = cbox.at(2).get<int>();
        const int cy1 = cbox.at(3).get<int>();
        CHECK(cx0 >= 0);
        CHECK(cy0 >= 0);
        CHECK(cx1 <= 320);
        CHECK(cy1 <= 190);
        CHECK(cx0 <= 160);
        CHECK(cy0 <= 94);
        CHECK(cx1 >= 181);
        CHECK(cy1 >= 118);
        CHECK(x_item->at("context_width") == cx1 - cx0);
        CHECK(x_item->at("context_height") == cy1 - cy0);
        const fs::path context_rel = x_item->at("context_path").get<std::string>();
        const auto context_decoded = common::decode_image(options.training_dump_dir / context_rel);
        REQUIRE(context_decoded);
        const common::Image ci = context_decoded.value();
        CHECK(ci.width == cx1 - cx0);
        CHECK(ci.height == cy1 - cy0);
        bool context_ink = false;
        bool context_paper = false;
        for (int y = 0; y < ci.height; ++y) {
            for (int x = 0; x < ci.width; ++x) {
                const int page_x = cx0 + x;
                const int page_y = cy0 + y;
                const uint8_t value = ci.pixel(x, y)[0];
                if (page_x >= 160 && page_x < 181 && page_y >= 94 && page_y < 118 && value < 128) {
                    context_ink = true;
                }
                if (value > 200) {
                    context_paper = true;
                }
            }
        }
        CHECK(context_ink);
        CHECK(context_paper);

        // 灰度字形：来自 tab_input 灰度图，尺寸 = bbox，像素与上下文内的候选区逐像素一致。
        const fs::path gray_rel = x_item->at("gray_path").get<std::string>();
        const auto gray_decoded = common::decode_image(options.training_dump_dir / gray_rel);
        REQUIRE(gray_decoded);
        const common::Image gi = gray_decoded.value();
        REQUIRE(gi.width == 21);
        REQUIRE(gi.height == 24);
        bool gray_matches_context = true;
        bool gray_ink = false;
        bool gray_paper = false;
        for (int y = 0; y < 24; ++y) {
            for (int x = 0; x < 21; ++x) {
                const uint8_t value = gi.pixel(x, y)[0];
                if (value != ci.pixel(160 - cx0 + x, 94 - cy0 + y)[0]) {
                    gray_matches_context = false;
                }
                if (value < 128)
                    gray_ink = true;
                if (value > 200)
                    gray_paper = true;
            }
        }
        CHECK(gray_matches_context);
        CHECK(gray_ink);
        CHECK(gray_paper);

        measure::MeasureCellsOptions options2 = options;
        options2.training_dump_dir = root / "exp2";
        REQUIRE(measure::read_measure_cells(meta, window, inputs, options2));
        CHECK(read_file_bytes(json1) ==
              read_file_bytes(options2.training_dump_dir / "cells/cell_7.json"));
        CHECK(read_file_bytes(options.training_dump_dir / mask_rel) ==
              read_file_bytes(options2.training_dump_dir / mask_rel));
        CHECK(read_file_bytes(options.training_dump_dir / context_rel) ==
              read_file_bytes(options2.training_dump_dir / context_rel));
        CHECK(read_file_bytes(options.training_dump_dir / gray_rel) ==
              read_file_bytes(options2.training_dump_dir / gray_rel));
    }

    SECTION("multi-rest cells do not export TAB candidates") {
        skeleton::MeasureCrop mr = m;
        mr.multi_rest_count = 3;
        window.measures = {mr};
        measure::MeasureCellsOptions options;
        options.training_dump_dir = root / "exp_mr";
        const std::vector<measure::MeasureCellInput> inputs = {{4, 4, 3}};
        REQUIRE(measure::read_measure_cells(meta, window, inputs, options));
        CHECK(!fs::exists(options.training_dump_dir / "cells/cell_7.json"));
    }
}
