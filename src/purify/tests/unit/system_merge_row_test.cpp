#include "catch_amalgamated.hpp"

#include <cstddef>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

#include "system_merge_fixture.hpp"

using namespace aiaomr::purify::test::system_merge;

// 行模式（video_row）与 stitch_domain 显式分派：乱序帧打包、旧顺序路径等价。
TEST_CASE("row mode: 乱序帧只保留完整行、跨帧去重后打包成页", "[purify][system][row]") {
    CHECK(PurifyOptions{}.row_mode);
    const Image canvas = make_page_canvas();
    // 上帧含系统 0/1/2 完整、系统 3 只露 staff（TAB 被帧底切掉）；
    // 下帧从系统 1 的 TAB 尾巴开始，含系统 2/3/4 完整。两帧乱序输入。
    const Image upper = crop_rows(canvas, 0, 900);
    const Image lower = crop_rows(canvas, 400, 1000);
    const std::vector<Image> ordered{upper, lower};
    const std::vector<Image> shuffled{lower, upper};

    const StitchOutput ordered_out = run_stitch_rows(ordered);
    REQUIRE_FALSE(ordered_out.pages.empty());
    // 完整行 0/1/2 + 2/3/4 去重后 = 5 条；乱序输入也是 5 条。
    const auto total_rows = [](const StitchOutput& out) {
        int rows = 0;
        for (const aiaomr::purify::detail::StitchedPage& page : out.pages) {
            rows += static_cast<int>(page_bands_structured(page.image).size());
        }
        return rows;
    };
    CHECK(total_rows(ordered_out) == 5);
    const StitchOutput shuffled_out = run_stitch_rows(shuffled);
    CHECK(total_rows(shuffled_out) == 5);
    // 系统 2 在两帧都完整 → 只留一份；被帧底/帧顶切半的行由同一行的完整观测覆盖
    // （row_partial_covered）或判为无法合并（row_partial_unmerged），不再静默丢弃。
    CHECK(count_warnings(ordered_out, "row_duplicate_dropped") == 1);
    CHECK(count_warnings(ordered_out, "row_partial_covered") +
              count_warnings(ordered_out, "row_partial_unmerged") >=
          1);
    CHECK(count_warnings(shuffled_out, "row_duplicate_dropped") == 1);
    // 打包后的每一行都保持完整 staff 五线 + TAB 四弦。
    for (const aiaomr::purify::detail::StitchedPage& page : shuffled_out.pages) {
        for (const SystemBand& band : page_bands_structured(page.image)) {
            CHECK(band.staff_lines == kStaffLines);
            CHECK(band.tab_lines == kTabLines);
        }
    }
    // 确定性：同输入重复运行，页数/页高/行数完全一致。
    const StitchOutput again = run_stitch_rows(shuffled);
    REQUIRE(again.pages.size() == shuffled_out.pages.size());
    for (std::size_t index = 0; index < again.pages.size(); ++index) {
        CHECK(again.pages[index].image.height == shuffled_out.pages[index].image.height);
    }
    // M1 assembly dump：只读诊断 JSON（schema/observation ID/行数一致），不参与拼接输出。
    REQUIRE_FALSE(ordered_out.assembly_json.empty());
    const aiaomr::common::Json assembly = aiaomr::common::Json::parse(ordered_out.assembly_json);
    CHECK(assembly.at("schema_version") == 1);
    CHECK(assembly.at("layer") == "purify_stitch_assembly");
    CHECK(assembly.at("domain") == "video_row");
    CHECK(assembly.at("metrics").at("unique_rows") == total_rows(ordered_out));
    CHECK(assembly.at("output_rows").size() == static_cast<std::size_t>(total_rows(ordered_out)));
    REQUIRE_FALSE(assembly.at("fragments").empty());
    for (const aiaomr::common::Json& fragment : assembly.at("fragments")) {
        CHECK(fragment.at("observation_id").get<std::string>().rfind("f", 0) == 0);
        CHECK(fragment.at("content_hash").get<std::string>().size() == 8);
    }
}

TEST_CASE("stitch_domain 显式分派：ordered_sequence 走旧路径、video_row 走行模式",
          "[purify][system][row][domain]") {
    const Image canvas = make_page_canvas();
    const Image upper = crop_rows(canvas, 0, 900);
    const Image lower = crop_rows(canvas, 400, 1000);
    const std::vector<Image> ordered{upper, lower};

    // ordered_sequence：直接旧顺序拼接，不产生行模式 warning、输出与 row_mode=false 一致。
    const StitchOutput auto_ordered = run_stitch_domain(ordered, StitchDomain::kOrderedSequence);
    CHECK(count_warnings(auto_ordered, "row_mode_packed") == 0);
    CHECK(count_warnings(auto_ordered, "row_partial_merged") == 0);
    CHECK(count_warnings(auto_ordered, "row_partial_covered") == 0);
    CHECK(count_warnings(auto_ordered, "row_partial_unmerged") == 0);
    CHECK(count_warnings(auto_ordered, "row_duplicate_dropped") == 0);
    const StitchOutput old_path = run_stitch(ordered);
    REQUIRE(auto_ordered.pages.size() == old_path.pages.size());
    for (std::size_t index = 0; index < auto_ordered.pages.size(); ++index) {
        CHECK(auto_ordered.pages[index].image.height == old_path.pages[index].image.height);
        CHECK(auto_ordered.pages[index].image.width == old_path.pages[index].image.width);
    }

    // video_row：显式声明为视频截图，直接走行模式（无需顺序检测）。
    Image other = blank_page(kWidth, 900);
    paint_system(other, 60, 18, 24, 21);
    paint_system(other, 380, 18, 24, 22);
    paint_system(other, 700, 18, 24, 23);
    const std::vector<Image> shuffled{other, upper};
    const StitchOutput auto_shuffled = run_stitch_domain(shuffled, StitchDomain::kVideoRow);
    CHECK(count_warnings(auto_shuffled, "row_mode_packed") == 1);
}
