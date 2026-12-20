// 真实 hanabi bar71（cell44）：Otsu 只留下低对比符干上半段；Stems 参数无法补回，
// 正常路径用已有 hysteresis 二值图重试后应检出真实符干（x≈154），并遵守拍号排除区。
#include <cmath>
#include <cstdlib>
#include <filesystem>

#include "catch_amalgamated.hpp"

#include "aiaomr/measure/api.hpp"
#include "../fixture_cells.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
using measure::test::env_set;
using measure::test::FixtureCells;
using measure::test::load_fixture;

TEST_CASE("staff fixture: 低对比符干由 hysteresis 重试检出", "[measure][staff][fixture][stems]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (!env_set("AIAOMR_STAFF_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    FixtureCells fixture;
    REQUIRE(load_fixture(fs::path(env) / "V" / "hanabi", fixture));
    const auto it = fixture.by_index.find(44);
    REQUIRE(it != fixture.by_index.end());
    const skeleton::MeasureInput& target = fixture.crops[it->second];

    const auto result = measure::read_staff_symbols(target, measure::StaffSymbolOptions{});
    REQUIRE(result.ok());
    const measure::StaffSymbols& data = result.value();
    REQUIRE(data.stems.size() == 5);
    REQUIRE(data.beams.size() == 2);
    for (const auto& beam : data.beams) {
        CHECK(beam.stems.size() == 2);
    }
    bool found_replacement = false;
    for (const auto& stem : data.stems) {
        CHECK(stem.confidence > 0.5f);
        if (stem.notehead_indices.size() == 1 && stem.notehead_indices[0] == 2) {
            found_replacement = true;
            CHECK(std::abs(stem.x - 154.0f) <= 1.0f);
        }
    }
    CHECK(found_replacement);

    // 符干的 hysteresis 回退也必须遵守拍号排除区，不能从被排除的墨迹补回 stem。
    skeleton::MeasureInput excluded = target;
    excluded.glyph_exclusions.push_back(common::Rect{152, 38, 6, 63});
    const auto excluded_result =
        measure::read_staff_symbols(excluded, measure::StaffSymbolOptions{});
    REQUIRE(excluded_result.ok());
    CHECK(excluded_result.value().stems.size() == 4);
}
