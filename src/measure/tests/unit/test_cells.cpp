// measure 结果容器：单一 cells 容器按旧键重组的序列化契约。
// 只做结构断言：cells 乱序/缺子结果时，measure/rests/audit 三份 dump 仍按各自
// index 稳定排序、按旧键与旧 summary 口径写出，不合成图像、不调算法。
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;

namespace {

measure::MeasureData make_measure(int index, int columns) {
    measure::MeasureData data;
    data.index = index;
    data.time_beats = 4;
    data.time_beat_type = 4;
    for (int i = 0; i < columns; ++i) {
        measure::TabColumn column;
        column.x_ratio = 0.1f * static_cast<float>(i);
        column.confidence = 0.9;
        measure::TabNote note;
        note.string = 1;
        note.fret = i;
        column.notes.push_back(note);
        data.columns.push_back(column);
    }
    return data;
}

measure::RestData make_rests(int index, int count) {
    measure::RestData data;
    data.index = index;
    for (int i = 0; i < count; ++i) {
        measure::StaffRest rest;
        rest.kind = measure::RestKind::kQuarter;
        rest.confidence = 0.8;
        data.rests.push_back(rest);
    }
    return data;
}

measure::CoverageAudit make_audit(int index) {
    measure::CoverageAudit audit;
    audit.index = index;
    audit.uncovered_ink_ratio = 0.1;
    return audit;
}

} // namespace

TEST_CASE("measure cells: index() 取任一非空子结果，全空为 0", "[measure][cells]") {
    const measure::MeasureCell empty;
    CHECK(empty.index() == 0);
    measure::MeasureCell rest_only;
    rest_only.rests = make_rests(4, 1);
    CHECK(rest_only.index() == 4);
    measure::MeasureCell audit_only;
    audit_only.audit = make_audit(9);
    CHECK(audit_only.index() == 9);
    // A2：整格失败仍保留显示格 index（失败占位不让 index() 退化为 0）。
    measure::MeasureCell failed_only;
    failed_only.failures.push_back({12, "measure", "E_MEASURE_FAILED", "boom"});
    CHECK(failed_only.index() == 12);
}

TEST_CASE("measure cells: 三份 dump 按旧键重组并按各自 index 稳定排序", "[measure][cells]") {
    // cells 故意乱序，且第 2 格（先入）有 rests/audit、第 1 格（后入）只有 TAB；
    // 序列化适配层必须按各自子结果重组，缺失的子结果不能凭空出现在旧键数组里。
    measure::MeasureResult result;
    measure::MeasureCell second;
    second.measure = make_measure(2, 1);
    second.rests = make_rests(2, 2);
    second.audit = make_audit(2);
    result.cells.push_back(second);

    measure::MeasureCell first;
    first.measure = make_measure(1, 3);
    result.cells.push_back(first);

    const common::Json measure_json = measure::to_json(result);
    CHECK(measure_json.at("schema_version").get<int>() == 2);
    CHECK(measure_json.at("summary").at("cells").get<int>() == 2);
    CHECK(measure_json.at("summary").at("columns").get<int>() == 4);
    CHECK(measure_json.at("summary").at("notes").get<int>() == 4);
    const common::Json& measures = measure_json.at("measures");
    REQUIRE(measures.size() == 2);
    CHECK(measures.at(0).at("index").get<int>() == 1);
    CHECK(measures.at(1).at("index").get<int>() == 2);

    const common::Json rests_json = measure::to_json_rests(result);
    CHECK(rests_json.at("schema_version").get<int>() == 1);
    const common::Json& rest_cells = rests_json.at("rests");
    REQUIRE(rest_cells.size() == 1);
    CHECK(rest_cells.at(0).at("index").get<int>() == 2);
    CHECK(rests_json.at("summary").at("cells").get<int>() == 1);
    CHECK(rests_json.at("summary").at("rests").get<int>() == 2);

    const common::Json audit_json = measure::to_json_audits(result);
    CHECK(audit_json.at("schema_version").get<int>() == 1);
    const common::Json& audit_cells = audit_json.at("cells");
    REQUIRE(audit_cells.size() == 1);
    CHECK(audit_cells.at(0).at("index").get<int>() == 2);
    CHECK(audit_json.at("summary").at("cells").get<int>() == 1);
}
