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

measure::CoverageAudit audit_cell(const skeleton::MeasureInput& crop) {
    measure::MeasureData data;
    data.index = crop.index;
    measure::RestData rests;
    rests.index = crop.index;
    measure::StaffSymbols symbols;
    symbols.index = crop.index;
    const auto audit = measure::audit_measure(crop, data, rests, symbols, measure::AuditOptions{});
    REQUIRE(audit);
    return audit.value();
}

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

TEST_CASE("audit: 已知漏检裁片只统计像素", "[measure][audit][fixture]") {
    if (!env_set("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_MEASURE_AUDIT_FIXTURE_DIR to a CLI dump root");
        return;
    }
    FixtureCells fixture;
    REQUIRE(load_fixture(fs::path(std::getenv("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")), fixture));

    int checked = 0;
    for (const int index : {25, 52, 53, 96}) {
        const auto it = fixture.by_index.find(index);
        if (it == fixture.by_index.end()) {
            continue;
        }
        const measure::CoverageAudit value = audit_cell(fixture.crops[it->second]);
        // 像素统计仍在：残差墨迹比例 > 0、可能有 uncovered_ink warning。
        CHECK(value.uncovered_ink_ratio > 0.0);
        CHECK_FALSE(value.warnings.empty());
        CHECK(value.metrics.residual_ink_pixels > 0);
        CHECK(value.metrics.residual_components > 0);
        ++checked;
    }
    CHECK(checked > 0);
}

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

TEST_CASE("audit: audit.json 只输出覆盖率/警告，不含已删除的 site 指标",
          "[measure][audit][fixture]") {
    if (!env_set("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_MEASURE_AUDIT_FIXTURE_DIR to a CLI dump root");
        return;
    }
    FixtureCells fixture;
    REQUIRE(load_fixture(fs::path(std::getenv("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")), fixture));
    const measure::CoverageAudit value = audit_cell(fixture.crops.front());
    const common::Json cell = measure::to_json(value);

    for (const char* key : {"index", "uncovered_ink_ratio", "warnings"}) {
        CHECK(cell.contains(key));
    }
    CHECK_FALSE(cell.contains("candidates"));
    const common::Json& metrics = cell.at("metrics");
    for (const char* key : {"unexplained_ink_rate", "explained_coverage", "mask_coverage",
                            "residual_ink_pixels", "symbol_ink_pixels", "residual_components",
                            "detected_symbol_count", "mask_undercover_rate"}) {
        CHECK(metrics.contains(key));
    }
    for (const char* key : {"site_count", "site_rate_per_100_symbols", "site_area_deg2_median",
                            "site_area_deg2_p90", "attachment_components", "attachment_ratio",
                            "clipped_rate", "by_label", "suppressed_by", "candidates_removed"}) {
        CHECK_FALSE(metrics.contains(key));
    }

    // 聚合序列化从单一 cells 容器取 audit 子结果，这里只放一格验证旧键结构。
    measure::MeasureResult audit_result;
    measure::MeasureCell audit_cell;
    audit_cell.audit = value;
    audit_result.cells.push_back(audit_cell);
    const common::Json aggregate = measure::to_json_audits(audit_result);
    CHECK(aggregate.at("schema_version").get<int>() == 1);
    REQUIRE(aggregate.contains("summary"));
    const common::Json& summary = aggregate.at("summary");
    for (const char* key :
         {"candidates_removed", "candidate_total", "cells_with_candidates", "sites_total",
          "site_rate_per_100_symbols", "attachment_components_total", "attachment_ratio",
          "clipped_rate", "by_label", "suppressed_by"}) {
        CHECK_FALSE(summary.contains(key));
    }
    for (const char* key :
         {"warning_total", "unexplained_ink_rate", "explained_coverage", "detected_symbols_total",
          "residual_components_total", "mask_coverage_mean"}) {
        CHECK(summary.contains(key));
    }
    CHECK(summary.at("warning_total").get<int>() == static_cast<int>(value.warnings.size()));
}

TEST_CASE("audit: 空图除零安全、归一化指标闭合与序列化稳定", "[measure][audit][fixture]") {
    // 空图：所有指标为 0 且不崩溃（除零安全），warning 不静默。
    skeleton::MeasureInput empty_crop;
    empty_crop.index = 11;
    empty_crop.deg = 20.0f;
    empty_crop.image = common::Image{};
    const measure::CoverageAudit empty_audit = audit_cell(empty_crop);
    CHECK(empty_audit.metrics.unexplained_ink_rate == 0.0);
    CHECK(empty_audit.metrics.explained_coverage == 0.0);
    CHECK(empty_audit.metrics.residual_ink_pixels == 0);
    CHECK(empty_audit.metrics.symbol_ink_pixels == 0);
    CHECK(empty_audit.metrics.residual_components == 0);
    CHECK(empty_audit.metrics.detected_symbol_count == 0);
    CHECK_FALSE(empty_audit.warnings.empty()); // audit_unsupported，不静默
    const common::Json cell = measure::to_json(empty_audit);
    CHECK(common::write_json_string(cell) ==
          common::write_json_string(measure::to_json(empty_audit)));
    CHECK(cell.at("index").get<int>() == 11);
    CHECK(cell.contains("uncovered_ink_ratio"));
    CHECK_FALSE(cell.contains("candidates"));
    CHECK(cell.contains("warnings"));

    if (!env_set("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_MEASURE_AUDIT_FIXTURE_DIR for normalized-metric fixture checks");
        return;
    }
    FixtureCells fixture;
    REQUIRE(load_fixture(fs::path(std::getenv("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")), fixture));
    const auto it = fixture.by_index.find(96);
    if (it == fixture.by_index.end()) {
        SUCCEED("fixture has no cell 96");
        return;
    }
    const measure::CoverageAudit audit = audit_cell(fixture.crops[it->second]);
    const measure::CoverageMetrics& metrics = audit.metrics;
    // explained + unexplained 应闭合为 1（同一分母）。
    const double closure = metrics.explained_coverage + metrics.unexplained_ink_rate;
    if (metrics.residual_ink_pixels + metrics.symbol_ink_pixels > 0) {
        CHECK(std::abs(closure - 1.0) < 1e-9);
    }
    for (const double value :
         {metrics.mask_coverage_hard, metrics.mask_coverage_symbol, metrics.mask_undercover_rate}) {
        CHECK(value >= 0.0);
        CHECK(value <= 1.0);
    }
    CHECK(metrics.residual_components >= 0);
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
