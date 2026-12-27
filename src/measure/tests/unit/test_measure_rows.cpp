// T17：其它 kept staff 行内容读取契约（合成最小输入形状 + 现有真实 fixture 休止；不是页面样本）：
//   - 全部 kept staff 行（含 target）逐行读 symbols(row-local)+rests(crop.image 帧)，不合并；
//   - staff-only/无 TAB 路径可用；per-row 元数据只透传行自身值（不读 global meta.clef/key）；
//   - multi-rest 空占位不读图；非目标行失败隔离；legacy rows 空 → 无其它行；
//   - 真实 fixture 多行 per-row rests 数与 crop 帧平移正确（不 2×/不合并）。
// 行图在窗口 images.rows（与 rows 同下标）；缺图按 local_box 从整格图现裁。
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../fixture_cells.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
using measure::test::env_set;
using measure::test::FixtureCells;
using measure::test::load_fixture;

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

void fill_ellipse(common::Image& image, double cx, double cy, double a, double b,
                  double angle_deg) {
    const double theta = angle_deg * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(theta);
    const double sn = std::sin(theta);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const double dx = x - cx;
            const double dy = y - cy;
            const double lx = dx * cs + dy * sn;
            const double ly = -dx * sn + dy * cs;
            if (lx * lx / (a * a) + ly * ly / (b * b) <= 1.0) {
                plot(image, x, y);
            }
        }
    }
}

bool has_head_near(const measure::StaffSymbols& symbols, double cx, double cy) {
    for (const measure::NoteHead& head : symbols.noteheads) {
        if (std::hypot(head.cx - cx, head.cy - cy) <= 9.0) {
            return true;
        }
    }
    return false;
}

skeleton::ScoreMeta make_meta() {
    skeleton::ScoreMeta meta;
    meta.string_count = 0; // staff-only（无 TAB）
    meta.target_track = "bass";
    // global meta 故意与任意行不同：T17 不得用它覆盖 per-row clef/key。
    meta.clef = skeleton::Clef::kUnknown;
    meta.key = skeleton::KeySignature{1, 5, true};
    return meta;
}

struct StageInputs {
    skeleton::ScoreMeta meta;
    skeleton::MeasureCropWindow window;
};

// 两 staff 行（other top=40、target top=200）+ 无 TAB 的合成裁片；行内符头 row-local (70,70)。
StageInputs make_two_staff(int index, bool target_second) {
    constexpr int kWidth = 280;
    constexpr int kHeight = 360;
    constexpr double kDeg = 20.0;
    common::Image image = white_image(kWidth, kHeight);
    for (const int top : {40, 200}) {
        for (int line = 0; line < 5; ++line) {
            const int y = top + line * 20;
            for (int x = 0; x < kWidth; ++x) {
                plot(image, x, y);
                plot(image, x, y + 1);
            }
        }
        fill_ellipse(image, 70.0, top + 50.0, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0);
    }
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.deg = static_cast<float>(kDeg);
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    const auto row = [](int top, bool target, const char* track, common::Instrument instrument,
                        int transpose, skeleton::Clef clef, int key, int row_index) {
        skeleton::MeasureRow item;
        item.kind = skeleton::RowKind::kStaff;
        item.box = common::Rect{0, top - 20, 280, 150};
        item.local_box = common::Rect{0, top - 20, 280, 150};
        item.lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
        item.target = target;
        item.track = track;
        item.staff = 0;
        item.instrument = instrument;
        item.transpose_semitones = transpose;
        item.clef = clef;
        item.key_fifths = key;
        item.key_explicit = true;
        item.row_index = row_index;
        return item;
    };
    skeleton::MeasureRow first = row(40, !target_second, "vocal", common::Instrument::kVocal, 0,
                                     skeleton::Clef::kTreble, 2, 0);
    skeleton::MeasureRow second = row(200, target_second, "bass", common::Instrument::kBass, -12,
                                      skeleton::Clef::kBass, -3, 1);
    skeleton::MeasureCropImages images;
    images.image = image;
    images.rows = {common::crop_region(image, first.local_box),
                   common::crop_region(image, second.local_box)};
    images.staff_image = target_second ? images.rows[1] : images.rows[0];
    crop.staff_local_box = target_second ? second.local_box : first.local_box;
    crop.staff_lines = target_second ? second.lines : first.lines;
    crop.rows = {std::move(first), std::move(second)};
    StageInputs out;
    out.meta = make_meta();
    out.window.measures = {std::move(crop)};
    out.window.images = {std::move(images)};
    return out;
}

} // namespace

TEST_CASE("T17 read_measure_rows: 全部 kept staff 行独立读（staff-only/无 TAB），per-row 元数据/帧",
          "[measure][staff_rows][multirow]") {
    StageInputs input = make_two_staff(1, true);
    const auto read = measure::read_measure_rows(
        input.meta, input.window, {}, measure::StaffSymbolOptions{}, measure::RestOptions{});
    REQUIRE(read.ok());
    const measure::StaffRowsReadResult& result = read.value();
    CHECK(result.failures.empty());
    REQUIRE(result.rows.size() == 2); // target 也在 rows；无合并
    const measure::StaffRowSymbols& other = result.rows[0];
    const measure::StaffRowSymbols& target = result.rows[1];
    CHECK_FALSE(other.target);
    CHECK(target.target);
    CHECK(other.row_index == 0);
    CHECK(target.row_index == 1);
    // 行自身 clef/key 透传（不读 global meta kUnknown/5）。
    CHECK(other.clef == skeleton::Clef::kTreble);
    CHECK(other.key_fifths == 2);
    CHECK(target.clef == skeleton::Clef::kBass);
    CHECK(target.key_fifths == -3);
    CHECK(other.track == "vocal");
    CHECK(target.track == "bass");
    CHECK(other.instrument == common::Instrument::kVocal);
    CHECK(target.instrument == common::Instrument::kBass);
    REQUIRE(target.transpose_semitones.has_value());
    CHECK(*target.transpose_semitones == -12);
    // 每行 symbols row-local（各自 1 个符头在 (70,70)，不合并、不 2×）。
    REQUIRE(other.symbols.noteheads.size() == 1);
    REQUIRE(target.symbols.noteheads.size() == 1);
    CHECK(has_head_near(other.symbols, 70.0, 70.0));
    CHECK(has_head_near(target.symbols, 70.0, 70.0));
    // staff-only rest 路径可用（无 TAB 也读，不报 tab 缺失失败）。
    CHECK(other.rests.has_value());
    CHECK(target.rests.has_value());
}

TEST_CASE("T17 read_measure_rows: 非目标失败隔离、multi-rest 空占位、legacy rows 空",
          "[measure][staff_rows][isolation]") {
    SECTION("非目标行失败只进 failures，目标行仍读") {
        StageInputs input = make_two_staff(1, true);
        input.window.measures[0].rows[0].local_box =
            common::Rect{5000, 5000, 10, 10}; // 越界行盒 → 现裁空图
        input.window.images[0].rows[0] = {};  // 缺行图 → 按 local_box 现裁
        const auto read = measure::read_measure_rows(
            input.meta, input.window, {}, measure::StaffSymbolOptions{}, measure::RestOptions{});
        REQUIRE(read.ok());
        const measure::StaffRowsReadResult& result = read.value();
        REQUIRE(result.rows.size() == 2);
        REQUIRE(result.failures.size() == 1);
        CHECK(result.failures[0].stage == "staff_row");
        CHECK(result.failures[0].index == 1);
        CHECK(result.failures[0].message.find("vocal") != std::string::npos);
        CHECK(result.rows[0].symbols.noteheads.empty());
        CHECK_FALSE(result.rows[0].rests.has_value());
        REQUIRE(result.rows[1].symbols.noteheads.size() == 1);
        CHECK(result.rows[1].rests.has_value());
    }
    SECTION("multi-rest 格不读图：保留全部 kept staff 行空占位") {
        StageInputs input = make_two_staff(1, true);
        input.window.measures[0].multi_rest_count = 3;
        input.window.measures[0].deg = 0.0f; // 若误读会立刻失败（证明跳过）
        const std::vector<measure::MeasureCellInput> inputs = {
            {input.window.measures[0].time_beats, input.window.measures[0].time_beat_type,
             input.window.measures[0].multi_rest_count}};
        const auto read =
            measure::read_measure_rows(input.meta, input.window, inputs,
                                       measure::StaffSymbolOptions{}, measure::RestOptions{});
        REQUIRE(read.ok());
        CHECK(read.value().failures.empty());
        REQUIRE(read.value().rows.size() == 2);
        for (const measure::StaffRowSymbols& row : read.value().rows) {
            CHECK(row.symbols.noteheads.empty());
            CHECK_FALSE(row.rests.has_value());
        }
    }
    SECTION("legacy 单 staff+TAB（rows 空）不变：无其它 kept 行") {
        StageInputs input = make_two_staff(1, true);
        input.window.measures[0].rows.clear();
        input.window.images[0].rows.clear();
        const auto read = measure::read_measure_rows(
            input.meta, input.window, {}, measure::StaffSymbolOptions{}, measure::RestOptions{});
        REQUIRE(read.ok());
        CHECK(read.value().rows.empty());
        CHECK(read.value().failures.empty());
    }
}

TEST_CASE("T17 read_measure_rows: 真实 fixture 多行 per-row rests（crop.image 帧、不合并）",
          "[measure][staff_rows][rest][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (!env_set("AIAOMR_STAFF_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    FixtureCells fixture;
    REQUIRE(load_fixture(fs::path(env) / "P" / "kletka", fixture));
    const auto it = fixture.by_index.find(1);
    REQUIRE(it != fixture.by_index.end());
    skeleton::MeasureInput base = fixture.crops[it->second];
    const common::Rect local{12, 0, base.image.width - 12, base.image.height};
    const common::Image row_image = common::crop_region(base.image, local);
    // 单行基线：同一行图/staff_local_box（row-local 帧）。
    skeleton::MeasureInput single;
    single.index = base.index;
    single.deg = base.deg;
    single.image = row_image;
    single.staff_lines = base.staff_lines;
    single.staff_local_box = common::Rect{0, 0, row_image.width, row_image.height};
    measure::MeasureData tab;
    tab.index = base.index;
    measure::RestOptions rest_options;
    const auto baseline = measure::read_rests(single, tab, rest_options, nullptr);
    REQUIRE(baseline);
    REQUIRE_FALSE(baseline.value().rests.empty());

    skeleton::MeasureCrop multi;
    multi.index = base.index;
    multi.deg = base.deg;
    multi.time_beats = 4;
    multi.time_beat_type = 4;
    multi.staff_local_box = local;
    multi.staff_lines = base.staff_lines;
    skeleton::MeasureCropImages multi_images;
    multi_images.image = base.image;
    multi_images.staff_image = row_image;
    for (int row_index = 0; row_index < 2; ++row_index) {
        skeleton::MeasureRow row;
        row.kind = skeleton::RowKind::kStaff;
        row.box =
            common::Rect{base.box.x + local.x, base.box.y + local.y, local.width, local.height};
        row.local_box = local;
        row.lines = base.staff_lines;
        row.row_index = row_index;
        row.target = row_index == 1;
        row.track = row_index == 1 ? "bass" : "vocal";
        row.instrument = row_index == 1 ? common::Instrument::kBass : common::Instrument::kVocal;
        row.transpose_semitones = row_index == 1 ? -12 : 0;
        row.clef = row_index == 1 ? skeleton::Clef::kBass : skeleton::Clef::kTreble;
        row.key_fifths = row_index == 1 ? -3 : 2;
        row.key_explicit = true;
        multi.rows.push_back(std::move(row));
        multi_images.rows.push_back(row_image);
    }
    skeleton::ScoreMeta meta = make_meta();
    skeleton::MeasureCropWindow window;
    window.measures = {std::move(multi)};
    window.images = {std::move(multi_images)};
    const std::vector<measure::MeasureCellInput> inputs = {{4, 4, 1}};
    const auto read = measure::read_measure_rows(
        meta, window, inputs, measure::StaffSymbolOptions{}, measure::RestOptions{});
    REQUIRE(read.ok());
    CHECK(read.value().failures.empty());
    REQUIRE(read.value().rows.size() == 2);
    for (const measure::StaffRowSymbols& row : read.value().rows) {
        REQUIRE(row.rests.has_value());
        const measure::RestData& rests = *row.rests;
        // 每行各读一份（不合并成 2×）；框回到 crop.image 帧 = 单行基线 + local 偏移。
        REQUIRE(rests.rests.size() == baseline.value().rests.size());
        for (std::size_t i = 0; i < rests.rests.size(); ++i) {
            const measure::StaffRest& expected = baseline.value().rests[i];
            const measure::StaffRest& actual = rests.rests[i];
            CHECK(actual.box.x == expected.box.x + local.x);
            CHECK(actual.box.y == expected.box.y + local.y);
            CHECK(actual.kind == expected.kind);
        }
    }
}
