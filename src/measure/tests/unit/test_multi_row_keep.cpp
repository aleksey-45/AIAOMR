// T16：多行 + keep_crop_sub_images=false（row.image 为空、仅 local_box/image）。
// 真实多行样本缺失，fixture 级：用现有 P/kletka 真实裁片构造两行等价 staff 行（第 2 行
// target、第 1 行其它轨），验证：
//   - 多行不合并：read_staff_symbols 只读目标行；read_staff_rows 逐行 row-local 返回；
//   - rows[].local_box 现裁与 row.image 现成时逐行结果一致；
//   - 目标行 rests 只读目标行并回到 crop.image 帧（不合并其它行）。
// 不合成页面样本。
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <utility>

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

// 两行指向同一真实裁片区（fixture 级等价多行）；第 2 行为 target，keep=false 时 row.image 空。
skeleton::MeasureInput make_multi_row(const skeleton::MeasureInput& base, const common::Rect& local,
                                      int row_count, bool keep_images) {
    skeleton::MeasureInput multi;
    multi.index = base.index;
    multi.deg = base.deg;
    multi.image = base.image;
    multi.staff_lines = base.staff_lines;
    multi.staff_local_box = local;
    if (keep_images) {
        multi.staff_image = common::crop_region(base.image, local);
    }
    for (int row_index = 0; row_index < row_count; ++row_index) {
        const bool target = row_index == row_count - 1;
        skeleton::MeasureRow row;
        row.kind = skeleton::RowKind::kStaff;
        row.box =
            common::Rect{base.box.x + local.x, base.box.y + local.y, local.width, local.height};
        row.local_box = local;
        row.lines = base.staff_lines;
        row.row_index = row_index;
        row.target = target;
        row.track = target ? "bass" : "vocal";
        row.staff = 0;
        row.instrument = target ? common::Instrument::kBass : common::Instrument::kVocal;
        row.transpose_semitones = target ? -12 : 0;
        row.clef = target ? skeleton::Clef::kBass : skeleton::Clef::kTreble;
        row.key_fifths = target ? -2 : 2;
        row.key_explicit = true;
        if (keep_images) {
            row.image = common::crop_region(base.image, local);
        }
        multi.rows.push_back(std::move(row));
    }
    return multi;
}

struct KeepInputs {
    skeleton::MeasureInput baseline;
    skeleton::MeasureInput keep_false;
    skeleton::MeasureInput keep_true;
};

// 同一 local_box：单行基线 + 两行 keep=false（row.image 为空）+ 两行 keep=true。
KeepInputs build_keep_inputs(const skeleton::MeasureInput& base, const common::Rect& local) {
    KeepInputs out;
    out.baseline.index = base.index;
    out.baseline.deg = base.deg;
    out.baseline.image = common::crop_region(base.image, local);
    out.baseline.staff_lines = base.staff_lines;
    out.keep_false = make_multi_row(base, local, 2, false);
    out.keep_true = make_multi_row(base, local, 2, true);
    REQUIRE(out.keep_false.rows.size() == 2);
    REQUIRE(out.keep_false.rows[0].image.empty());
    REQUIRE_FALSE(out.keep_true.rows[0].image.empty());
    return out;
}

} // namespace

TEST_CASE("T16 multi-row per-row: 不合并；keep=false/true 逐行一致；target=第2行",
          "[measure][staff][rest][multirow][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (!env_set("AIAOMR_STAFF_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    FixtureCells fixture;
    REQUIRE(load_fixture(fs::path(env) / "P" / "kletka", fixture));

    SECTION("read_staff_symbols / read_staff_rows 逐行 row-local、不合并") {
        const auto it = fixture.by_index.find(3);
        REQUIRE(it != fixture.by_index.end());
        const auto staff_png = common::decode_image(fs::path(env) / "P" / "kletka" / "dump" /
                                                    "skeleton" / "measure_3.staff.png");
        REQUIRE(staff_png.ok());
        skeleton::MeasureInput base = fixture.crops[it->second];
        base.image = staff_png.value();
        REQUIRE(base.staff_lines.size() >= 2);
        const common::Rect local{12, 0, base.image.width - 12, base.image.height};
        const KeepInputs inputs = build_keep_inputs(base, local);
        measure::StaffSymbolOptions options;
        const auto base_result = measure::read_staff_symbols(inputs.baseline, options);
        REQUIRE(base_result);
        REQUIRE_FALSE(base_result.value().noteheads.empty());
        const std::string baseline_json =
            common::write_json_string(measure::to_json(base_result.value()));

        // 多行 read_staff_symbols 只读目标行（第 2 行），不合并、不重绑下标。
        const auto off_target = measure::read_staff_symbols(inputs.keep_false, options);
        REQUIRE(off_target);
        const auto on_target = measure::read_staff_symbols(inputs.keep_true, options);
        REQUIRE(on_target);
        CHECK(common::write_json_string(measure::to_json(off_target.value())) == baseline_json);
        CHECK(common::write_json_string(measure::to_json(on_target.value())) == baseline_json);
        CHECK(off_target.value().noteheads.size() == base_result.value().noteheads.size());

        // read_staff_rows 返回两行各自一份 row-local 符号（各 = 单行基线，不是 2×）。
        const auto off_rows = measure::read_staff_rows(inputs.keep_false, options);
        REQUIRE(off_rows);
        const auto on_rows = measure::read_staff_rows(inputs.keep_true, options);
        REQUIRE(on_rows);
        REQUIRE(off_rows.value().size() == 2);
        REQUIRE(on_rows.value().size() == 2);
        for (std::size_t row = 0; row < 2; ++row) {
            CHECK(common::write_json_string(measure::to_json(off_rows.value()[row].symbols)) ==
                  baseline_json);
            CHECK(common::write_json_string(measure::to_json(on_rows.value()[row].symbols)) ==
                  baseline_json);
            CHECK(off_rows.value()[row].row_index == static_cast<int>(row));
            CHECK(off_rows.value()[row].target == (row == 1));
            CHECK(off_rows.value()[row].track == (row == 1 ? "bass" : "vocal"));
            CHECK(off_rows.value()[row].staff == 0);
            CHECK(off_rows.value()[row].transpose_semitones.has_value());
            CHECK(*off_rows.value()[row].transpose_semitones == (row == 1 ? -12 : 0));
            CHECK(off_rows.value()[row].clef ==
                  (row == 1 ? skeleton::Clef::kBass : skeleton::Clef::kTreble));
            CHECK(off_rows.value()[row].key_fifths == (row == 1 ? -2 : 2));
            CHECK(off_rows.value()[row].key_explicit);
        }
    }

    SECTION("read_rests 只读目标行并回到 crop.image 帧（不合并）") {
        const auto it = fixture.by_index.find(1);
        REQUIRE(it != fixture.by_index.end());
        skeleton::MeasureInput base = fixture.crops[it->second];
        REQUIRE(base.staff_lines.size() >= 2);
        const common::Rect local{12, 0, base.image.width - 12, base.image.height};
        const KeepInputs inputs = build_keep_inputs(base, local);
        measure::MeasureData tab;
        measure::RestOptions options;
        const auto base_result = measure::read_rests(inputs.baseline, tab, options, nullptr);
        REQUIRE(base_result);
        const auto off_result = measure::read_rests(inputs.keep_false, tab, options, nullptr);
        REQUIRE(off_result);
        const auto on_result = measure::read_rests(inputs.keep_true, tab, options, nullptr);
        REQUIRE(on_result);
        CHECK(common::write_json_string(measure::to_json(off_result.value())) ==
              common::write_json_string(measure::to_json(on_result.value())));
        // 目标行只读一份（不 2×），并平移回 crop.image 帧（baseline 是 local 裁片帧）。
        REQUIRE(off_result.value().rests.size() == base_result.value().rests.size());
        for (std::size_t i = 0; i < base_result.value().rests.size(); ++i) {
            const measure::StaffRest& expected = base_result.value().rests[i];
            const measure::StaffRest& actual = off_result.value().rests[i];
            CHECK(actual.box.x == expected.box.x + local.x);
            CHECK(actual.box.y == expected.box.y + local.y);
            CHECK(actual.kind == expected.kind);
        }
    }

    SECTION("slide_pairs 逐行 row-local、不合并重绑") {
        FixtureCells night;
        REQUIRE(load_fixture(fs::path(env) / "P" / "night_dancer", night));
        const auto it = night.by_index.find(33);
        REQUIRE(it != night.by_index.end());
        const auto staff_png = common::decode_image(fs::path(env) / "P" / "night_dancer" / "dump" /
                                                    "skeleton" / "measure_33.staff.png");
        REQUIRE(staff_png.ok());
        skeleton::MeasureInput base = night.crops[it->second];
        base.image = staff_png.value();
        REQUIRE(base.staff_lines.size() >= 2);
        const common::Rect local{12, 0, base.image.width - 12, base.image.height};
        const KeepInputs inputs = build_keep_inputs(base, local);
        measure::StaffSymbolOptions options;
        const auto base_result = measure::read_staff_symbols(inputs.baseline, options);
        REQUIRE(base_result);
        REQUIRE_FALSE(base_result.value().slide_pairs.empty());
        const auto rows = measure::read_staff_rows(inputs.keep_false, options);
        REQUIRE(rows);
        REQUIRE(rows.value().size() == 2);
        for (const measure::StaffRowSymbols& row : rows.value()) {
            REQUIRE(row.symbols.slide_pairs.size() == base_result.value().slide_pairs.size());
            for (std::size_t i = 0; i < row.symbols.slide_pairs.size(); ++i) {
                const measure::StaffSlidePair& expected = base_result.value().slide_pairs[i];
                const measure::StaffSlidePair& actual = row.symbols.slide_pairs[i];
                CHECK(actual.kind == expected.kind);
                CHECK(actual.from_head == expected.from_head); // 行本地下标，不 +head_base
                CHECK(actual.to_head == expected.to_head);
                CHECK(actual.slide_box.x == expected.slide_box.x); // row-local，不平移 local.x
                CHECK(actual.slide_box.y == expected.slide_box.y);
            }
        }
    }
}
