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

#include "../../internal.hpp"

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

TEST_CASE("row_input: 多行优先 row.image 清洗图（外来行墨迹不进符号），缺图才按 local_box 现裁",
          "[measure][staff][multirow][rowcrop]") {
    // 合成两行系统（非页面样本）：raw crop.image 含上下两行；target 的 local_box 覆盖整格
    // （RowCrop 前的宽行框）。row.image 是 purify RowCrop 清洗后的 owned 行图（只留本行 ink，
    // 原点 = row.box，与 local_box 同帧）。若 row_input 仍从 raw crop 现裁，target 会读回
    // 下行符头；修复后只读 row.image 的 4 个上行符头，行内坐标相对 row.box（非页面坐标）。
    constexpr int kWidth = 280;
    constexpr int kHeight = 420;
    constexpr double kDeg = 20.0;
    constexpr int kTop = 60;
    constexpr int kBottom = 280;
    constexpr int kLocalTop = 40; // local_box / row.box 的 y（crop.box 原点在 page y=0）
    const int xs[] = {45, 105, 165, 225};
    const auto draw_staff = [&](common::Image& image, int page_top) {
        for (int line = 0; line < 5; ++line) {
            const int y = page_top + static_cast<int>(std::lround(line * kDeg));
            for (int x = 0; x < kWidth; ++x) {
                plot(image, x, y);
                plot(image, x, y + 1);
            }
        }
        for (const int x : xs) {
            fill_ellipse(image, x, page_top + 50.0, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0);
        }
    };
    common::Image raw = white_image(kWidth, kHeight);
    draw_staff(raw, kTop);
    draw_staff(raw, kBottom);
    // 清洗图与 local_box 同尺寸（280x380），坐标原点 = row.box；上行在 row-local y=20..120。
    common::Image cleaned_top = white_image(kWidth, kHeight - kLocalTop);
    draw_staff(cleaned_top, kTop - kLocalTop);
    common::Image cleaned_bottom = white_image(kWidth, kHeight - kLocalTop);
    draw_staff(cleaned_bottom, kBottom - kLocalTop);

    const common::Rect row_box{0, kLocalTop, kWidth, kHeight - kLocalTop};
    const std::vector<float> top_lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
    const std::vector<float> bottom_lines = {240.0f, 260.0f, 280.0f, 300.0f, 320.0f};
    const auto make_staff_row = [&](bool target, const char* track, common::Instrument instrument,
                                    int transpose, skeleton::Clef clef, int key, int row_index,
                                    const std::vector<float>& lines, const common::Image& image) {
        skeleton::MeasureRow row;
        row.kind = skeleton::RowKind::kStaff;
        row.box = row_box;
        row.local_box = row_box;
        row.image = image;
        row.lines = lines;
        row.target = target;
        row.track = track;
        row.instrument = instrument;
        row.transpose_semitones = transpose;
        row.clef = clef;
        row.key_fifths = key;
        row.key_explicit = true;
        row.row_index = row_index;
        return row;
    };
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = static_cast<float>(kDeg);
    crop.box = common::Rect{0, 0, kWidth, kHeight};
    crop.image = raw;
    crop.staff_image = cleaned_top;
    crop.staff_local_box = row_box;
    crop.staff_lines = top_lines;
    crop.rows = {make_staff_row(true, "bass", common::Instrument::kBass, -12, skeleton::Clef::kBass,
                                -3, 0, top_lines, cleaned_top),
                 make_staff_row(false, "vocal", common::Instrument::kVocal, 0,
                                skeleton::Clef::kTreble, 2, 1, bottom_lines, cleaned_bottom)};

    // 返回图必须就是清洗后的 owned 行图（同 local_box 尺寸/帧），且下行位置已去墨。
    common::Image scratch;
    const common::Image& row_image = measure::detail::row_input(crop, crop.rows[0], scratch);
    CHECK(row_image.width == row_box.width);
    CHECK(row_image.height == row_box.height);
    CHECK(row_image.pixels == cleaned_top.pixels);
    CHECK(row_image.row(kBottom - kLocalTop + 50)[45] == 245); // raw 下行符头处已清洗
    // keep=false 缺 row.image 时仍按 local_box 从 crop.image 现裁（旧行为/坐标帧不变）。
    skeleton::MeasureRow no_image = crop.rows[0];
    no_image.image = {};
    const common::Image& fallback = measure::detail::row_input(crop, no_image, scratch);
    const common::Image raw_at_box = common::crop_region(crop.image, row_box);
    CHECK(fallback.width == row_box.width);
    CHECK(fallback.height == row_box.height);
    CHECK(fallback.pixels == raw_at_box.pixels);
    CHECK(raw_at_box.row(kBottom - kLocalTop + 50)[45] < 100); // raw 里确有外来行符头

    // 行读取：target 只读上行 4 头，其它行只读下行 4 头；坐标为 row-local（相对 row.box）。
    const auto rows = measure::read_staff_rows(crop, measure::StaffSymbolOptions{});
    REQUIRE(rows.ok());
    REQUIRE(rows.value().size() == 2);
    const measure::StaffSymbols& top = rows.value()[0].symbols;
    const measure::StaffSymbols& bottom = rows.value()[1].symbols;
    REQUIRE(top.noteheads.size() == 4);
    REQUIRE(bottom.noteheads.size() == 4);
    for (const int x : xs) {
        CHECK(has_head_near(top, x, kTop - kLocalTop + 50.0));
        CHECK_FALSE(has_head_near(top, x, kBottom - kLocalTop + 50.0));
        CHECK(has_head_near(bottom, x, kBottom - kLocalTop + 50.0));
        CHECK_FALSE(has_head_near(bottom, x, kTop - kLocalTop + 50.0));
    }
}

TEST_CASE("T16 target selection: 声明的目标行不可读时不回退到另一条可读行",
          "[measure][staff][target]") {
    common::Image image = white_image(280, 220);
    skeleton::MeasureCrop crop = make_crop(1, image);
    skeleton::MeasureRow declared_target =
        make_row(true, "bass", common::Instrument::kBass, -12, skeleton::Clef::kBass, -3, 1, 60);
    declared_target.lines.clear(); // 目标行缺线位 → 不可读
    skeleton::MeasureRow other =
        make_row(false, "vocal", common::Instrument::kVocal, 0, skeleton::Clef::kTreble, 2, 0, 60);
    crop.rows = {other, declared_target};
    skeleton::SkeletonResult skeleton = make_skeleton({crop});

    const auto read = measure::read_staff_cells(skeleton, {});
    REQUIRE_FALSE(read.ok());
    CHECK(read.error().message.find("target staff row is not readable") != std::string::npos);

    const auto rows = measure::read_staff_rows(skeleton::measure_crop_input(skeleton.measures[0]),
                                               measure::StaffSymbolOptions{});
    REQUIRE_FALSE(rows.ok());
    CHECK(rows.error().message.find("target staff row is not readable") != std::string::npos);
}
