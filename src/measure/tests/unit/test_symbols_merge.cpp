#include "catch_amalgamated.hpp"

#include "aiaomr/measure/api.hpp"

#include "../../staff/symbols/staff_symbols_extra.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;

TEST_CASE("measure staff merge: evidence 随行偏移平移", "[measure][staff][merge]") {
    measure::StaffSymbols merged;
    merged.index = 1;
    merged.noteheads.emplace_back();

    measure::StaffSymbols part;
    part.index = 1;
    measure::Evidence evidence;
    evidence.kind = "tab_digit";
    evidence.box = common::Rect{10, 20, 5, 6};
    part.evidence.push_back(evidence);
    measure::Accidental accidental;
    accidental.box = common::Rect{1, 2, 3, 4};
    accidental.notehead_index = 0;
    part.accidentals.push_back(accidental);

    measure::detail::staff::append_shifted_extras(merged, part, 7, 11);

    REQUIRE(merged.evidence.size() == 1);
    CHECK(merged.evidence[0].box.x == 17);
    CHECK(merged.evidence[0].box.y == 31);
    REQUIRE(merged.accidentals.size() == 1);
    CHECK(merged.accidentals[0].box.x == 8);
    CHECK(merged.accidentals[0].box.y == 13);
    // merged 已有 1 个符头、part 有 0 个：行内下标要整体加 1。
    CHECK(merged.accidentals[0].notehead_index == 1);
}