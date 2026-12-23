// T16：measure 目标轨多行/多轨契约（合成最小输入形状，不是页面样本）：
//   - 目标非首行：按 row.target 选目标；目标符号/其它行各自 row-local、不合并；
//   - 非目标行读失败只进 row_failures，不阻断目标主链；
//   - 多 staff 0/>1 target、track 与 meta.target_track 不一致 → E_MEASURE_FAILED（不猜/不合并）。
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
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

skeleton::MeasureCrop make_crop(int index, common::Image image) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.deg = 20.0f;
    crop.image = std::move(image);
    crop.staff_lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
    crop.staff_local_box = common::Rect{0, 40, 280, 150};
    crop.staff_image = common::crop_region(crop.image, crop.staff_local_box);
    return crop;
}

skeleton::MeasureRow make_row(bool target, const char* track, common::Instrument instrument,
                              int transpose, skeleton::Clef clef, int key, int row_index, int top) {
    skeleton::MeasureRow row;
    row.kind = skeleton::RowKind::kStaff;
    row.box = common::Rect{0, top - 20, 280, 150};
    row.local_box = common::Rect{0, top - 20, 280, 150};
    row.lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
    row.target = target;
    row.track = track;
    row.instrument = instrument;
    row.transpose_semitones = transpose;
    row.clef = clef;
    row.key_fifths = key;
    row.key_explicit = true;
    row.row_index = row_index;
    return row;
}

skeleton::SkeletonResult make_skeleton(std::vector<skeleton::MeasureCrop> crops) {
    skeleton::SkeletonResult skeleton;
    skeleton.meta.string_count = 4;
    skeleton.meta.target_track = "bass";
    skeleton.meta.clef = skeleton::Clef::kBass;
    skeleton.meta.key = skeleton::KeySignature{1, -3, true};
    skeleton.measures = std::move(crops);
    return skeleton;
}

} // namespace

TEST_CASE("T16 read_staff_cells: 目标非首行、逐行 row-local、非目标失败不阻断目标",
          "[measure][staff][cells][multirow]") {
    // 目标 staff 行在 top=60（行图 y=40..190，行内符头 y=70）；首行是越界空图的其它轨。
    common::Image image = white_image(280, 220);
    for (int line = 0; line < 5; ++line) {
        const int y = 60 + line * 20;
        for (int x = 0; x < 280; ++x) {
            plot(image, x, y);
            plot(image, x, y + 1);
        }
    }
    fill_ellipse(image, 70.0, 110.0, 0.66 * 20.0, 0.66 * 20.0 * 0.6, -35.0);
    skeleton::MeasureCrop crop = make_crop(1, image);
    skeleton::MeasureRow other =
        make_row(false, "vocal", common::Instrument::kVocal, 0, skeleton::Clef::kTreble, 2, 0, 60);
    other.image = {}; // keep=false 的越界行：行读失败（row_input 裁出空图）
    other.local_box = common::Rect{5000, 5000, 10, 10};
    skeleton::MeasureRow target =
        make_row(true, "bass", common::Instrument::kBass, -12, skeleton::Clef::kBass, -3, 1, 60);
    target.image = common::crop_region(crop.image, target.local_box);
    crop.rows = {other, target};
    crop.staff_local_box = target.local_box;
    crop.staff_lines = target.lines;
    crop.staff_image = target.image;
    skeleton::SkeletonResult skeleton = make_skeleton({crop});
    const auto read = measure::read_staff_cells(skeleton, {});
    REQUIRE(read.ok());
    const measure::StaffReadResult& stage = read.value();
    REQUIRE(stage.symbols.size() == 1);
    CHECK(stage.failures.empty()); // 目标成功
    REQUIRE(stage.rows.size() == 2);
    CHECK_FALSE(stage.rows[0].target);
    CHECK(stage.rows[1].target);
    CHECK(stage.rows[1].row_index == 1);
    CHECK(stage.rows[1].track == "bass");
    CHECK(stage.rows[1].instrument == common::Instrument::kBass);
    REQUIRE(stage.rows[1].transpose_semitones.has_value());
    CHECK(*stage.rows[1].transpose_semitones == -12);
    REQUIRE(stage.symbols[0].noteheads.size() == 1);
    CHECK(has_head_near(stage.symbols[0], 70.0, 70.0)); // 目标行 row-local
    CHECK(has_head_near(stage.rows[1].symbols, 70.0, 70.0));
    // 非目标行失败：只进 row_failures + warning，不影响目标符号。
    REQUIRE(stage.row_failures.size() == 1);
    CHECK(stage.row_failures[0].index == 1);
    CHECK(stage.row_failures[0].stage == "staff_row");
    CHECK(stage.row_failures[0].code == "E_MEASURE_FAILED");
    REQUIRE_FALSE(stage.rows[0].symbols.warnings.empty());
    CHECK(stage.rows[0].symbols.warnings[0].code == "staff_row_failed");
    CHECK(stage.rows[0].symbols.noteheads.empty());
}

TEST_CASE("T16 target selection: 缺失/歧义/track 不一致硬错，不合并", "[measure][staff][target]") {
    common::Image image = white_image(280, 220);
    skeleton::MeasureCrop crop = make_crop(1, image);
    crop.rows = {
        make_row(false, "vocal", common::Instrument::kVocal, 0, skeleton::Clef::kTreble, 2, 0, 60),
        make_row(false, "bass", common::Instrument::kBass, -12, skeleton::Clef::kBass, -3, 1, 60)};
    skeleton::SkeletonResult skeleton = make_skeleton({crop});
    const auto missing = measure::read_staff_cells(skeleton, {});
    REQUIRE_FALSE(missing.ok());
    CHECK(missing.error().message.find("no target") != std::string::npos);
    const auto rows_missing = measure::read_staff_rows(
        skeleton::measure_crop_input(skeleton.measures[0]), measure::StaffSymbolOptions{});
    REQUIRE_FALSE(rows_missing.ok());
    CHECK(rows_missing.error().message.find("no target") != std::string::npos);
    const auto measure_missing =
        measure::read_measure_cells(skeleton, {}, measure::MeasureCellsOptions{});
    REQUIRE_FALSE(measure_missing.ok());
    CHECK(measure_missing.error().message.find("no target") != std::string::npos);

    skeleton.measures[0].rows[1].target = true; // 恰好一个目标
    skeleton.meta.target_track = "guitar";      // 与目标行 track=bass 不一致
    const auto mismatch = measure::read_staff_cells(skeleton, {});
    REQUIRE_FALSE(mismatch.ok());
    CHECK(mismatch.error().message.find("meta.target_track") != std::string::npos);

    skeleton.meta.target_track = "bass";
    skeleton.measures[0].rows[0].target = true; // 两个目标 → 歧义
    const auto ambiguous = measure::read_staff_cells(skeleton, {});
    REQUIRE_FALSE(ambiguous.ok());
    CHECK(ambiguous.error().message.find("multiple target") != std::string::npos);
}
