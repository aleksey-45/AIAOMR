#include "catch_amalgamated.hpp"

#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"

#include "../../stitch/row/row_assembler.hpp"

namespace common = aiaomr::common;
namespace purify = aiaomr::purify;

TEST_CASE("purify row mode: top partial 的 covered 槽位带 bottom 段偏移",
          "[purify][row][coverage]") {
    purify::PurifyOptions options;
    int row_count = 0;
    std::vector<common::Image> images;
    std::vector<purify::Mask> masks;
    purify::detail::RowAssembler assembler(images, masks, options, &row_count);
    assembler.bottom_fragments.resize(2);
    assembler.top_fragments.resize(2);
    assembler.covered_flags.assign(4, 0);
    assembler.coverage_ncc.assign(4, 0.95);
    assembler.coverage_number.assign(4, 0.95);
    assembler.coverage_barline.assign(4, 1.0);

    assembler.record_covered_top(1, purify::detail::RowRef{0, 0}, purify::detail::RowRef{1, 0});

    // top 段从 bottom_fragments.size() 开始：top[1] 的全局槽位是 3，不是 1。
    CHECK(assembler.covered_flags[3] == 1);
    CHECK(assembler.covered_flags[1] == 0);
    CHECK(assembler.covered_count == 1);
}