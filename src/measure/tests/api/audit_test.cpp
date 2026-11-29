// measure 残差墨迹覆盖审计（CoverageAudit）API 测试。
//
// 真实裁片 fixture（不合成页）：
//   AIAOMR_MEASURE_AUDIT_FIXTURE_DIR：CLI dump root，目录下有 dump/skeleton/skeleton.json
//     与 dump/skeleton/measure_N.crop.png（例如 build/tmp/final_m20）。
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

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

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

}  // namespace

TEST_CASE("audit: 已知漏检裁片能被标出（空检测输入）", "[measure][audit][fixture]") {
    const char* env = std::getenv("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_MEASURE_AUDIT_FIXTURE_DIR to a CLI dump root (e.g. build/tmp/final_m20)");
        return;
    }
    Fixture fixture;
    REQUIRE(load_fixture(fs::path(env), fixture));

    // 全休止格（旧 da_shi 25/52/53）与整格 staff 漏检格（旧 da_shi 96）：清空检测结果，
    // 审计必须从残差墨迹里给出候选与 warning（只报告，不猜音符）。
    const int cells[] = {25, 52, 53, 96};
    int checked = 0;
    for (const int index : cells) {
        const auto it = fixture.by_index.find(index);
        if (it == fixture.by_index.end()) {
            continue;
        }
        const skeleton::MeasureCrop& crop = fixture.crops[it->second];
        measure::MeasureData data;
        data.index = crop.index;
        measure::RestData rests;
        rests.index = crop.index;
        measure::StaffSymbols symbols;
        symbols.index = crop.index;
        const auto audit = measure::audit_measure(crop, data, rests, symbols,
                                                  measure::AuditOptions{});
        REQUIRE(audit);
        const measure::CoverageAudit& value = audit.value();
        // 所有格：残差墨迹必须被统计到（比例 > 0）。
        CHECK(value.uncovered_ink_ratio > 0.0);
        CHECK_FALSE(value.warnings.empty());
        // 整格 staff 漏检（96）：必须有候选；全休止格（25/52/53）的休止字形很扁，
        // 在“行线整带掩码 + 长横去除”下可能被削成碎片，候选不保证（已知限制，待标定）。
        if (index == 96) {
            CHECK(value.candidates.size() >= 3);
        }
        ++checked;
    }
    CHECK(checked > 0);
}

TEST_CASE("audit: P 单元真实检出后残差候选接近 0", "[measure][audit][fixture]") {
    const char* env = std::getenv("AIAOMR_STAFF_FIXTURE_DIR");
    if (env == nullptr || *env == '\0') {
        SUCCEED("set AIAOMR_STAFF_FIXTURE_DIR to build/tmp/staff_fixtures");
        return;
    }
    const fs::path root(env);
    REQUIRE(fs::is_directory(root));
    Fixture fixture;
    REQUIRE(load_fixture(root / "P" / "kletka", fixture));
    REQUIRE(fixture.strings > 0);

    measure::ReadOptions read_options;
    measure::RestOptions rest_options;
    measure::StaffSymbolOptions symbol_options;
    int checked = 0;
    std::size_t candidate_total = 0;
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
        candidate_total += audit.value().candidates.size();
        ++checked;
    }
    CHECK(checked > 0);
    // P 印谱：检出符号解释掉绝大部分墨迹；M4 起 artifact 不再删除、只打标签，
    // site 数会明显增加（由 eval gate 的 label-aware P 控制，单测只防无界暴涨/崩溃）。
    CHECK(candidate_total <= 200);
}

TEST_CASE("audit: audit.json 旧字段兼容（bbox/area/ink_ratio/guess）", "[measure][audit][fixture]") {
    const char* env = std::getenv("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR");
    if (env == nullptr || *env == '\\0') {
        SUCCEED("set AIAOMR_MEASURE_AUDIT_FIXTURE_DIR to a CLI dump root");
        return;
    }
    Fixture fixture;
    REQUIRE(load_fixture(fs::path(env), fixture));
    REQUIRE(!fixture.crops.empty());
    const skeleton::MeasureCrop& crop = fixture.crops.front();
    measure::MeasureData data;
    data.index = crop.index;
    measure::RestData rests;
    rests.index = crop.index;
    measure::StaffSymbols symbols;
    symbols.index = crop.index;
    const auto audit = measure::audit_measure(crop, data, rests, symbols,
                                              measure::AuditOptions{});
    REQUIRE(audit);
    const common::Json cell = measure::to_json(audit.value());
    // 旧 audit.json 读取方依赖的字段必须仍在（不因 mask 精修改动 schema）。
    CHECK(cell.contains("index"));
    CHECK(cell.contains("uncovered_ink_ratio"));
    CHECK(cell.contains("candidates"));
    CHECK(cell.contains("warnings"));
    for (const auto& candidate : cell.at("candidates")) {
        CHECK(candidate.contains("bbox"));
        CHECK(candidate.contains("area"));
        CHECK(candidate.contains("ink_ratio"));
        CHECK(candidate.contains("guess"));
        const std::string guess = candidate.at("guess").get<std::string>();
        CHECK((guess == "head" || guess == "rest" || guess == "tab_digit" || guess == "other"));
    }
    // v3 M1：candidate.labels 与 metrics.clipped_rate/mask_undercover_rate/by_label 字段兼容。
    for (const auto& candidate : cell.at("candidates")) {
        CHECK(candidate.contains("labels"));
        CHECK(candidate.at("labels").is_array());
    }
    CHECK(cell.at("metrics").contains("clipped_rate"));
    CHECK(cell.at("metrics").contains("mask_undercover_rate"));
    CHECK(cell.at("metrics").contains("by_label"));
    CHECK(cell.at("metrics").contains("suppressed_by"));
    const common::Json aggregate = measure::to_json_audits({audit.value()});
    CHECK(aggregate.at("schema_version").get<int>() == 1);
    CHECK(aggregate.contains("summary"));
}

TEST_CASE("audit: 归一化指标公式与除零安全", "[measure][audit][fixture]") {
    // 空图：所有归一化指标必须为 0 且不崩溃（除零安全）。
    skeleton::MeasureCrop empty_crop;
    empty_crop.index = 11;
    empty_crop.deg = 20.0f;
    empty_crop.image = common::Image{};
    measure::MeasureData data;
    data.index = 11;
    measure::RestData rests;
    rests.index = 11;
    measure::StaffSymbols symbols;
    symbols.index = 11;
    const auto empty_audit = measure::audit_measure(empty_crop, data, rests, symbols,
                                                    measure::AuditOptions{});
    REQUIRE(empty_audit);
    CHECK(empty_audit.value().metrics.unexplained_ink_rate == 0.0);
    CHECK(empty_audit.value().metrics.site_rate_per_100_symbols == 0.0);
    CHECK(empty_audit.value().metrics.attachment_ratio == 0.0);
    CHECK(empty_audit.value().metrics.site_area_deg2_median == 0.0);

    const char* env = std::getenv("AIAOMR_MEASURE_AUDIT_FIXTURE_DIR");
    if (env == nullptr || *env == '\\0') {
        SUCCEED("set AIAOMR_MEASURE_AUDIT_FIXTURE_DIR for normalized-metric fixture checks");
        return;
    }
    Fixture fixture;
    REQUIRE(load_fixture(fs::path(env), fixture));
    const auto it = fixture.by_index.find(96);
    if (it == fixture.by_index.end()) {
        SUCCEED("fixture has no cell 96");
        return;
    }
    const skeleton::MeasureCrop& crop = fixture.crops[it->second];
    measure::MeasureData fixture_data;
    fixture_data.index = crop.index;
    measure::RestData fixture_rests;
    fixture_rests.index = crop.index;
    measure::StaffSymbols fixture_symbols;
    fixture_symbols.index = crop.index;
    const auto audit = measure::audit_measure(crop, fixture_data, fixture_rests,
                                              fixture_symbols, measure::AuditOptions{});
    REQUIRE(audit);
    const measure::CoverageMetrics& metrics = audit.value().metrics;
    // 无检测符号时 denominator 只含内容墨迹：explained + unexplained 应闭合为 1。
    const double closure = metrics.explained_coverage + metrics.unexplained_ink_rate;
    if (metrics.residual_ink_pixels + metrics.symbol_ink_pixels > 0) {
        CHECK(std::abs(closure - 1.0) < 1e-9);
    }
    CHECK(metrics.attachment_ratio >= 0.0);
    CHECK(metrics.attachment_ratio <= 1.0);
    CHECK(metrics.site_rate_per_100_symbols >= 0.0);
    const common::Json cell = measure::to_json(audit.value());
    CHECK(cell.contains("metrics"));
    CHECK(cell.at("metrics").contains("unexplained_ink_rate"));
    CHECK(cell.at("metrics").contains("site_area_deg2_median"));
}

TEST_CASE("audit: 序列化稳定、空图不崩溃", "[measure][audit]") {
    skeleton::MeasureCrop crop;
    crop.index = 7;
    crop.deg = 20.0f;
    crop.image = common::Image{};
    measure::MeasureData data;
    data.index = 7;
    measure::RestData rests;
    rests.index = 7;
    measure::StaffSymbols symbols;
    symbols.index = 7;
    const auto audit = measure::audit_measure(crop, data, rests, symbols,
                                              measure::AuditOptions{});
    REQUIRE(audit);
    const measure::CoverageAudit& value = audit.value();
    CHECK_FALSE(value.warnings.empty());  // audit_unsupported，不静默
    const std::string first = common::write_json_string(measure::to_json(value));
    CHECK(first == common::write_json_string(measure::to_json(value)));
    const common::Json cell = measure::to_json(value);
    CHECK(cell.at("index").get<int>() == 7);
    CHECK(cell.contains("uncovered_ink_ratio"));
    CHECK(cell.contains("candidates"));
    CHECK(cell.contains("warnings"));
}
