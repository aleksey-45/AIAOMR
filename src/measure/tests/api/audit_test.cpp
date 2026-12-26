// measure 残差墨迹覆盖审计（CoverageAudit）API/e2e 测试。
//
// task-80：uncovered candidate/site 检测已删除，audit 只做 mask/覆盖率像素统计。
// 真实裁片 fixture（不合成页）：
//   AIAOMR_MEASURE_AUDIT_FIXTURE_DIR：CLI dump root，目录下有 dump/skeleton/skeleton.json
//     与 dump/skeleton/measure_N.crop.png。
//   AIAOMR_STAFF_FIXTURE_DIR：既有 staff fixture（P/V 单元目录，目录下有 dump/skeleton）。
// 环境变量缺失时 SKIP（按仓库测试约定：不合成页、不引入二进制 fixture）。
// mask 的 accepted/rejected 语义与坐标帧单测见 unit/audit_evidence_mask_test.cpp。
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../internal/evidence_semantics.hpp"
#include "../fixture_cells.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::measure::detail;
using measure::test::env_set;
using measure::test::FixtureCells;
using measure::test::load_fixture;

namespace {

// 与生产编排同序读一格：measure → symbols → rests；P e2e 容忍单步失败（沿用旧行为），
// night_dancer 证据对照要求三步都成功。
struct CellRead {
    measure::MeasureData data;
    measure::StaffSymbols symbols;
    measure::RestData rests;
    bool data_ok{false};
    bool symbols_ok{false};
    bool rests_ok{false};
};

CellRead read_cell(const skeleton::MeasureInput& crop, int strings) {
    CellRead out;
    out.data.index = crop.index;
    out.symbols.index = crop.index;
    out.rests.index = crop.index;
    measure::MeasureContext context;
    context.strings = strings;
    if (const auto read = measure::read_measure(crop, context, measure::ReadOptions{}); read) {
        out.data = read.value();
        out.data_ok = true;
    }
    if (const auto symbols = measure::read_staff_symbols(crop, measure::StaffSymbolOptions{});
        symbols) {
        out.symbols = symbols.value();
        out.symbols_ok = true;
    }
    if (const auto rests =
            measure::read_rests(crop, out.data, measure::RestOptions{}, &out.symbols);
        rests) {
        out.rests = rests.value();
        out.rests_ok = true;
    }
    return out;
}

} // namespace

TEST_CASE("audit: P 单元真实检出后 unexplained 低", "[measure][audit][fixture]") {
    if (!env_set("AIAOMR_STAFF_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    FixtureCells fixture;
    REQUIRE(
        load_fixture(fs::path(std::getenv("AIAOMR_STAFF_FIXTURE_DIR")) / "P" / "kletka", fixture));
    REQUIRE(fixture.strings > 0);

    int checked = 0;
    double rate_sum = 0.0;
    for (const skeleton::MeasureInput& crop : fixture.crops) {
        if (checked >= 8) {
            break;
        }
        if (crop.multi_rest_count > 1) {
            continue;
        }
        const CellRead cell = read_cell(crop, fixture.strings);
        const auto audit = measure::audit_measure(crop, cell.data, cell.rests, cell.symbols,
                                                  measure::AuditOptions{});
        REQUIRE(audit);
        rate_sum += audit.value().metrics.unexplained_ink_rate;
        ++checked;
    }
    CHECK(checked > 0);
    // P 印谱：检出符号解释掉绝大部分墨迹（task-80 只保留像素统计，不做候选门限）。
    CHECK(rate_sum / static_cast<double>(checked) < 0.25);
}

TEST_CASE("audit: rejected evidence 不进 mask，清除后指标不变（night_dancer fixture）",
          "[measure][audit][fixture][evidence]") {
    if (!env_set("AIAOMR_STAFF_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    FixtureCells fixture;
    REQUIRE(load_fixture(fs::path(std::getenv("AIAOMR_STAFF_FIXTURE_DIR")) / "P" / "night_dancer",
                         fixture));
    int checked = 0;
    for (const int index : {2, 3, 4}) { // 基线里这些格有 rests.evidence（挑 3 格控测试耗时）
        const auto it = fixture.by_index.find(index);
        if (it == fixture.by_index.end()) {
            continue;
        }
        const skeleton::MeasureInput& crop = fixture.crops[it->second];
        const CellRead cell = read_cell(crop, fixture.strings);
        if (!cell.data_ok || !cell.symbols_ok || !cell.rests_ok) {
            continue;
        }
        if (cell.rests.evidence.empty() && cell.symbols.evidence.empty()) {
            continue;
        }
        const auto with = measure::audit_measure(crop, cell.data, cell.rests, cell.symbols,
                                                 measure::AuditOptions{});
        REQUIRE(with);
        measure::RestData cleared_rests = cell.rests;
        std::erase_if(cleared_rests.evidence, [](const measure::Evidence& item) {
            return !detail::evidence_explains_ink(item.kind);
        });
        measure::StaffSymbols cleared_symbols = cell.symbols;
        std::erase_if(cleared_symbols.evidence, [](const measure::Evidence& item) {
            return !detail::evidence_explains_ink(item.kind);
        });
        const auto without = measure::audit_measure(crop, cell.data, cleared_rests, cleared_symbols,
                                                    measure::AuditOptions{});
        REQUIRE(without);
        CHECK(with.value().metrics.symbol_ink_pixels == without.value().metrics.symbol_ink_pixels);
        CHECK(with.value().metrics.residual_ink_pixels ==
              without.value().metrics.residual_ink_pixels);
        CHECK(with.value().uncovered_ink_ratio ==
              Catch::Approx(without.value().uncovered_ink_ratio).margin(1e-12));
        CHECK(with.value().metrics.explained_coverage ==
              Catch::Approx(without.value().metrics.explained_coverage).margin(1e-12));
        CHECK(with.value().metrics.mask_coverage_symbol ==
              Catch::Approx(without.value().metrics.mask_coverage_symbol).margin(1e-12));
        ++checked;
    }
    CHECK(checked > 0);
}

TEST_CASE("audit: 已融合 pair slide 的弧墨迹进 symbol mask（不进 residual）",
          "[measure][audit][slide_pair]") {
    // 合成最小裁片（不依赖 fixture）：白底 + 一段弧形墨迹；symbols 只保留 slide_pairs
    // （slide_fusion 已把弧从 connectors 删除），验证弧墨迹不再计入 residual。
    skeleton::MeasureInput crop;
    crop.index = 1;
    crop.deg = 20.0f;
    crop.box = common::Rect{0, 0, 200, 120};
    crop.image.width = 200;
    crop.image.height = 120;
    crop.image.channels = 1;
    crop.image.pixels.assign(200 * 120, 245);
    crop.staff_lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
    const auto arc_y = [](int x) {
        return 60 + static_cast<int>(std::lround(
                        8.0 * std::sin(static_cast<double>(x - 60) / 80.0 * 3.14159265358979)));
    };
    for (int x = 60; x <= 140; ++x) {
        crop.image.row(arc_y(x))[x] = 30;
        crop.image.row(arc_y(x) + 1)[x] = 30;
    }
    measure::MeasureData data;
    data.index = 1;
    measure::RestData rests;
    rests.index = 1;
    measure::StaffSymbols symbols;
    symbols.index = 1;
    measure::StaffSlidePair pair;
    pair.kind = measure::StaffSlidePairKind::kLegatoSlide;
    pair.from_head = 0;
    pair.to_head = 1;
    pair.slide_box = common::Rect{60, 50, 80, 30};
    pair.slide_points = {common::PointF{60.0f, 60.0f}, common::PointF{140.0f, 60.0f}};
    pair.arc_box = common::Rect{60, 50, 80, 30};
    for (int x = 60; x <= 140; x += 2) {
        pair.arc_points.push_back(
            common::PointF{static_cast<float>(x), static_cast<float>(arc_y(x))});
    }
    symbols.slide_pairs.push_back(pair);

    const auto with_pair =
        measure::audit_measure(crop, data, rests, symbols, measure::AuditOptions{});
    REQUIRE(with_pair);
    measure::StaffSymbols empty_symbols;
    empty_symbols.index = 1;
    const auto without =
        measure::audit_measure(crop, data, rests, empty_symbols, measure::AuditOptions{});
    REQUIRE(without);
    CHECK(with_pair.value().metrics.residual_ink_pixels <
          without.value().metrics.residual_ink_pixels);
    CHECK(with_pair.value().metrics.symbol_ink_pixels > without.value().metrics.symbol_ink_pixels);
}
