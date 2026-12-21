// P0-13：多行 + keep_crop_sub_images=false（row.image 为空、仅 local_box/image）。
// 真实多行样本缺失，fixture 级：用现有 P/kletka 真实裁片构造两行等价 staff 行，验证
// rows[].local_box 现裁与 row.image 现成时结果逐字段一致；不合成页面样本。
// 多小节条内容宽 e2e 见 test_rest_decision.cpp。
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

// 两行指向同一真实裁片区（fixture 级等价多行）；keep=false 时 row.image 为空。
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
        skeleton::MeasureRow row;
        row.kind = skeleton::RowKind::kStaff;
        row.box =
            common::Rect{base.box.x + local.x, base.box.y + local.y, local.width, local.height};
        row.local_box = local;
        row.lines = base.staff_lines;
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

TEST_CASE("multi-row keep=false: symbols/rests 按 local_box 现裁并合并，与 keep=true 一致",
          "[measure][staff][rest][merge][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (!env_set("AIAOMR_STAFF_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    FixtureCells fixture;
    REQUIRE(load_fixture(fs::path(env) / "P" / "kletka", fixture));

    SECTION("read_staff_symbols") {
        const auto it = fixture.by_index.find(3);
        REQUIRE(it != fixture.by_index.end());
        const auto staff_png = common::decode_image(fs::path(env) / "P" / "kletka" / "dump" /
                                                    "skeleton" / "measure_3.staff.png");
        REQUIRE(staff_png.ok());
        // 真实 staff 子图与谱线位（staff_local_box.y=0，行线相对 staff 图）。
        skeleton::MeasureInput base = fixture.crops[it->second];
        base.image = staff_png.value();
        REQUIRE(base.staff_lines.size() >= 2);
        const common::Rect local{12, 0, base.image.width - 12, base.image.height};
        const KeepInputs inputs = build_keep_inputs(base, local);
        measure::StaffSymbolOptions options;
        const auto base_result = measure::read_staff_symbols(inputs.baseline, options);
        REQUIRE(base_result);
        const auto off_result = measure::read_staff_symbols(inputs.keep_false, options);
        REQUIRE(off_result);
        const auto on_result = measure::read_staff_symbols(inputs.keep_true, options);
        REQUIRE(on_result);

        // keep=false 与 keep=true 逐字段一致（to_json 不含 timings/counts）。
        CHECK(common::write_json_string(measure::to_json(off_result.value())) ==
              common::write_json_string(measure::to_json(on_result.value())));
        const measure::StaffSymbols& base_symbols = base_result.value();
        const measure::StaffSymbols& merged = off_result.value();
        REQUIRE_FALSE(base_symbols.noteheads.empty());
        REQUIRE(merged.noteheads.size() == base_symbols.noteheads.size() * 2);
        for (std::size_t i = 0; i < merged.noteheads.size(); ++i) {
            const measure::NoteHead& expected =
                base_symbols.noteheads[i % base_symbols.noteheads.size()];
            const measure::NoteHead& actual = merged.noteheads[i];
            CHECK(actual.box.x == expected.box.x + local.x);
            CHECK(actual.box.y == expected.box.y + local.y);
            CHECK(actual.cx == Catch::Approx(expected.cx + static_cast<float>(local.x)));
            CHECK(actual.cy == Catch::Approx(expected.cy + static_cast<float>(local.y)));
        }
    }

    SECTION("read_rests") {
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
        const measure::RestData& base_rests = base_result.value();
        const measure::RestData& merged = off_result.value();
        REQUIRE_FALSE(base_rests.rests.empty());
        REQUIRE(merged.rests.size() == base_rests.rests.size() * 2);
        for (std::size_t i = 0; i < merged.rests.size(); ++i) {
            const measure::StaffRest& expected = base_rests.rests[i % base_rests.rests.size()];
            const measure::StaffRest& actual = merged.rests[i];
            CHECK(actual.box.x == expected.box.x + local.x);
            CHECK(actual.box.y == expected.box.y + local.y);
            CHECK(actual.kind == expected.kind);
        }
    }

    SECTION("read_staff_symbols: 多行合并平移 slide_pairs 几何并重绑 head 下标") {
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
        const auto off_result = measure::read_staff_symbols(inputs.keep_false, options);
        REQUIRE(off_result);
        const measure::StaffSymbols& one = base_result.value();
        const measure::StaffSymbols& merged = off_result.value();
        REQUIRE_FALSE(one.slide_pairs.empty());
        REQUIRE(merged.slide_pairs.size() == one.slide_pairs.size() * 2);
        for (std::size_t i = 0; i < merged.slide_pairs.size(); ++i) {
            const measure::StaffSlidePair& expected = one.slide_pairs[i % one.slide_pairs.size()];
            const measure::StaffSlidePair& actual = merged.slide_pairs[i];
            const int head_base =
                static_cast<int>((i / one.slide_pairs.size()) * one.noteheads.size());
            CHECK(actual.kind == expected.kind);
            CHECK(actual.from_head == expected.from_head + head_base);
            CHECK(actual.to_head == expected.to_head + head_base);
            CHECK(actual.slide_box.x == expected.slide_box.x + local.x);
            CHECK(actual.slide_box.y == expected.slide_box.y + local.y);
            REQUIRE(actual.slide_points.size() == expected.slide_points.size());
            for (std::size_t point = 0; point < actual.slide_points.size(); ++point) {
                CHECK(actual.slide_points[point].x ==
                      Catch::Approx(expected.slide_points[point].x + local.x));
                CHECK(actual.slide_points[point].y ==
                      Catch::Approx(expected.slide_points[point].y + local.y));
            }
            REQUIRE(actual.arc_box.has_value() == expected.arc_box.has_value());
            if (expected.arc_box.has_value()) {
                CHECK(actual.arc_box->x == expected.arc_box->x + local.x);
                CHECK(actual.arc_box->y == expected.arc_box->y + local.y);
            }
        }
    }
}
