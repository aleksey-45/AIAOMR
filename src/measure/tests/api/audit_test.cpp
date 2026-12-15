// measure 残差墨迹覆盖审计（CoverageAudit）API 测试。
//
// task-80：uncovered candidate/site 检测已删除，audit 只做 mask/覆盖率像素统计。
// 真实裁片 fixture（不合成页）：
//   AIAOMR_MEASURE_AUDIT_FIXTURE_DIR：CLI dump root，目录下有 dump/skeleton/skeleton.json
//     与 dump/skeleton/measure_N.crop.png。
//   AIAOMR_STAFF_FIXTURE_DIR：既有 staff fixture（P/V 单元目录，目录下有 dump/skeleton）。
// 环境变量缺失时 SKIP（按仓库测试约定：不合成页、不引入二进制 fixture）。
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../audit/evidence_semantics.hpp"

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::measure::detail;

namespace {

struct Fixture {
    std::vector<skeleton::MeasureCrop> crops;
    std::map<int, std::size_t> by_index;  // display index -> crops 下标
    int strings{0};
};

bool load_fixture(const fs::path& root, Fixture& fixture) {
    fs::path dump = root / "dump";
    if (!fs::is_directory(dump)) {
        dump = root;  // 也接受直接指向 dump 目录
    }
    const auto json = common::parse_json_file(dump / "skeleton" / "skeleton.json");
    if (!json) {
        return false;
    }
    const common::Json& data = json.value();
    fixture.strings = data.contains("string_count") ? data.at("string_count").get<int>() : 0;
    std::map<int, const common::Json*> systems;
    for (const auto& system : data.at("systems")) {
        systems[system.at("index").get<int>()] = &system;
    }
    for (const auto& item : data.at("measures")) {
        skeleton::MeasureCrop crop;
        crop.index = item.at("index").get<int>();
        crop.deg = item.at("deg").get<float>();
        crop.page = item.at("page").get<int>();
        crop.system = item.at("system").get<int>();
        crop.multi_rest_count = item.at("multi_rest_count").get<int>();
        if (item.contains("header_clipped")) {
            crop.header_clipped = item.at("header_clipped").get<bool>();
        }
        const auto box = item.at("box");
        crop.box = common::Rect{box[0].get<int>(), box[1].get<int>(),
                                box[2].get<int>() - box[0].get<int>(),
                                box[3].get<int>() - box[1].get<int>()};
        // 审计在完整 crop.image 上跑：行线统一换成 crop.image 坐标，不设子图 offset。
        const auto system_it = systems.find(crop.system);
        if (system_it != systems.end()) {
            for (const auto& row : system_it->second->at("rows")) {
                const std::string kind = row.at("kind").get<std::string>();
                if (kind == "staff" && crop.staff_lines.empty()) {
                    for (const auto& line : row.at("lines")) {
                        crop.staff_lines.push_back(line.get<float>() -
                                                   static_cast<float>(crop.box.y));
                    }
                } else if (kind == "tab" && crop.tab_lines.empty()) {
                    for (const auto& line : row.at("lines")) {
                        crop.tab_lines.push_back(line.get<float>() -
                                                 static_cast<float>(crop.box.y));
                    }
                }
            }
        }
        const fs::path image_path =
            dump / "skeleton" / ("measure_" + std::to_string(crop.index) + ".crop.png");
        const auto image = common::decode_image(image_path);
        if (!image) {
            continue;
        }
        crop.image = image.value();
        fixture.by_index[crop.index] = fixture.crops.size();
        fixture.crops.push_back(std::move(crop));
    }
    return !fixture.crops.empty();
}

bool env_set(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0';
}

measure::CoverageAudit audit_cell(const skeleton::MeasureCrop& crop) {
    measure::MeasureData data;
    data.index = crop.index;
    measure::RestData rests;
    rests.index = crop.index;
    measure::StaffSymbols symbols;
    symbols.index = crop.index;
    const auto audit = measure::audit_measure(crop, data, rests, symbols,
                                              measure::AuditOptions{});
    REQUIRE(audit);
    return audit.value();
}

}  // namespace

TEST_CASE("audit: 已知漏检裁片只统计像素", "[measure][audit][fixture]") {
    if (!env_set("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_MEASURE_AUDIT_FIXTURE_DIR to a CLI dump root");
        return;
    }
    Fixture fixture;
    REQUIRE(load_fixture(fs::path(std::getenv("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")), fixture));

    const int cells[] = {25, 52, 53, 96};
    int checked = 0;
    for (const int index : cells) {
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
    const fs::path root(std::getenv("AIAOMR_STAFF_FIXTURE_DIR"));
    REQUIRE(fs::is_directory(root));
    Fixture fixture;
    REQUIRE(load_fixture(root / "P" / "kletka", fixture));
    REQUIRE(fixture.strings > 0);

    measure::ReadOptions read_options;
    measure::RestOptions rest_options;
    measure::StaffSymbolOptions symbol_options;
    int checked = 0;
    double rate_sum = 0.0;
    for (const skeleton::MeasureCrop& crop : fixture.crops) {
        if (checked >= 8) {
            break;
        }
        if (crop.multi_rest_count > 1) {
            continue;
        }
        measure::MeasureContext context;
        context.strings = fixture.strings;
        measure::MeasureData data;
        data.index = crop.index;
        if (const auto read = measure::read_measure(crop, context, read_options); read) {
            data = read.value();
        }
        measure::RestData rests;
        rests.index = crop.index;
        const auto symbols = measure::read_staff_symbols(crop, symbol_options);
        measure::StaffSymbols symbol_data;
        symbol_data.index = crop.index;
        if (symbols) {
            symbol_data = symbols.value();
        }
        if (const auto read = measure::read_rests(crop, data, rest_options, &symbol_data); read) {
            rests = read.value();
        }
        const auto audit = measure::audit_measure(crop, data, rests, symbol_data,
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
    Fixture fixture;
    REQUIRE(load_fixture(fs::path(std::getenv("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")), fixture));
    REQUIRE(!fixture.crops.empty());
    const measure::CoverageAudit value = audit_cell(fixture.crops.front());
    const common::Json cell = measure::to_json(value);

    CHECK(cell.contains("index"));
    CHECK(cell.contains("uncovered_ink_ratio"));
    CHECK_FALSE(cell.contains("candidates"));
    CHECK(cell.contains("warnings"));
    const common::Json& metrics = cell.at("metrics");
    CHECK(metrics.contains("unexplained_ink_rate"));
    CHECK(metrics.contains("explained_coverage"));
    CHECK(metrics.contains("mask_coverage"));
    CHECK(metrics.contains("residual_ink_pixels"));
    CHECK(metrics.contains("symbol_ink_pixels"));
    CHECK(metrics.contains("residual_components"));
    CHECK(metrics.contains("detected_symbol_count"));
    CHECK(metrics.contains("mask_undercover_rate"));
    CHECK_FALSE(metrics.contains("site_count"));
    CHECK_FALSE(metrics.contains("site_rate_per_100_symbols"));
    CHECK_FALSE(metrics.contains("site_area_deg2_median"));
    CHECK_FALSE(metrics.contains("site_area_deg2_p90"));
    CHECK_FALSE(metrics.contains("attachment_components"));
    CHECK_FALSE(metrics.contains("attachment_ratio"));
    CHECK_FALSE(metrics.contains("clipped_rate"));
    CHECK_FALSE(metrics.contains("by_label"));
    CHECK_FALSE(metrics.contains("suppressed_by"));
    CHECK_FALSE(metrics.contains("candidates_removed"));

    // 聚合序列化从单一 cells 容器取 audit 子结果，这里只放一格验证旧键结构。
    measure::MeasureResult audit_result;
    measure::MeasureCell audit_cell;
    audit_cell.audit = value;
    audit_result.cells.push_back(audit_cell);
    const common::Json aggregate = measure::to_json_audits(audit_result);
    CHECK(aggregate.at("schema_version").get<int>() == 1);
    REQUIRE(aggregate.contains("summary"));
    const common::Json& summary = aggregate.at("summary");
    CHECK_FALSE(summary.contains("candidates_removed"));
    CHECK_FALSE(summary.contains("candidate_total"));
    CHECK_FALSE(summary.contains("cells_with_candidates"));
    CHECK_FALSE(summary.contains("sites_total"));
    CHECK_FALSE(summary.contains("site_rate_per_100_symbols"));
    CHECK_FALSE(summary.contains("attachment_components_total"));
    CHECK_FALSE(summary.contains("attachment_ratio"));
    CHECK_FALSE(summary.contains("clipped_rate"));
    CHECK_FALSE(summary.contains("by_label"));
    CHECK_FALSE(summary.contains("suppressed_by"));
    CHECK(summary.contains("warning_total"));
    CHECK(summary.at("warning_total").get<int>() == static_cast<int>(value.warnings.size()));
    CHECK(summary.contains("unexplained_ink_rate"));
    CHECK(summary.contains("explained_coverage"));
    CHECK(summary.contains("detected_symbols_total"));
    CHECK(summary.contains("residual_components_total"));
    CHECK(summary.contains("mask_coverage_mean"));
}

TEST_CASE("audit: 归一化指标公式与除零安全", "[measure][audit][fixture]") {
    // 空图：所有指标为 0 且不崩溃（除零安全）。
    skeleton::MeasureCrop empty_crop;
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

    if (!env_set("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_MEASURE_AUDIT_FIXTURE_DIR for normalized-metric fixture checks");
        return;
    }
    Fixture fixture;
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
    CHECK(metrics.mask_coverage_hard >= 0.0);
    CHECK(metrics.mask_coverage_hard <= 1.0);
    CHECK(metrics.mask_coverage_symbol >= 0.0);
    CHECK(metrics.mask_coverage_symbol <= 1.0);
    CHECK(metrics.mask_undercover_rate >= 0.0);
    CHECK(metrics.mask_undercover_rate <= 1.0);
    CHECK(metrics.residual_components >= 0);
}

TEST_CASE("audit: rejected evidence 不进 mask，清除后指标不变（night_dancer fixture）",
          "[measure][audit][fixture][evidence]") {
    if (!env_set("AIAOMR_STAFF_FIXTURE_DIR")) {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path root(std::getenv("AIAOMR_STAFF_FIXTURE_DIR"));
    Fixture fixture;
    REQUIRE(load_fixture(root / "P" / "night_dancer", fixture));
    measure::ReadOptions read_options;
    measure::RestOptions rest_options;
    measure::StaffSymbolOptions symbol_options;
    const int cells[] = {2, 3, 4}; // 基线里这些格有 rests.evidence（挑 3 格控测试耗时）
    int checked = 0;
    for (const int index : cells) {
        const auto it = fixture.by_index.find(index);
        if (it == fixture.by_index.end()) {
            continue;
        }
        const skeleton::MeasureCrop& crop = fixture.crops[it->second];
        measure::MeasureContext context;
        context.strings = fixture.strings;
        const auto data = measure::read_measure(crop, context, read_options);
        if (!data) {
            continue;
        }
        const auto symbols = measure::read_staff_symbols(crop, symbol_options);
        if (!symbols) {
            continue;
        }
        const auto rests = measure::read_rests(crop, data.value(), rest_options, &symbols.value());
        if (!rests) {
            continue;
        }
        if (rests.value().evidence.empty() && symbols.value().evidence.empty()) {
            continue;
        }
        const auto with = measure::audit_measure(crop, data.value(), rests.value(), symbols.value(),
                                                 measure::AuditOptions{});
        REQUIRE(with);
        measure::RestData cleared_rests = rests.value();
        std::erase_if(cleared_rests.evidence, [](const measure::Evidence& item) {
            return !detail::evidence_explains_ink(item.kind);
        });
        measure::StaffSymbols cleared_symbols = symbols.value();
        std::erase_if(cleared_symbols.evidence, [](const measure::Evidence& item) {
            return !detail::evidence_explains_ink(item.kind);
        });
        const auto without = measure::audit_measure(crop, data.value(), cleared_rests,
                                                    cleared_symbols, measure::AuditOptions{});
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

TEST_CASE("audit: 序列化稳定、空图不崩溃", "[measure][audit]") {
    skeleton::MeasureCrop crop;
    crop.index = 7;
    crop.deg = 20.0f;
    crop.image = common::Image{};
    const measure::CoverageAudit value = audit_cell(crop);
    CHECK_FALSE(value.warnings.empty());  // audit_unsupported，不静默
    const std::string first = common::write_json_string(measure::to_json(value));
    CHECK(first == common::write_json_string(measure::to_json(value)));
    const common::Json cell = measure::to_json(value);
    CHECK(cell.at("index").get<int>() == 7);
    CHECK(cell.contains("uncovered_ink_ratio"));
    CHECK_FALSE(cell.contains("candidates"));
    CHECK(cell.contains("warnings"));
}
