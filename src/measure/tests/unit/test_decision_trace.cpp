// B6/DE-RESCUE 后 decision trace 契约：独立 trace 文件 schema v2、旧 staff/rests JSON 兼容、
// rest TAB 不可用 trace、预算声明与确定性。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../evidence/trace_json.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;
namespace fs = std::filesystem;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::measure::detail;

namespace {

constexpr double kDeg = 20.0;
constexpr uint8_t kPaper = 245;
constexpr int kCell = 4;

common::Image blank_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(width) * height, kPaper);
    return image;
}

skeleton::MeasureInput make_crop(int width, int height, std::vector<float> lines) {
    skeleton::MeasureInput crop;
    crop.index = kCell;
    crop.deg = static_cast<float>(kDeg);
    crop.image = blank_image(width, height);
    crop.staff_lines = std::move(lines);
    return crop;
}

measure::DecisionTrace make_trace(const char* rule_id, bool passed, bool accepted) {
    measure::DecisionTrace trace;
    trace.rule_id = rule_id;
    trace.rule = "fixture rule";
    trace.scope = "head";
    trace.target = "notehead.filled";
    trace.evidence = "weighted_zncc";
    trace.check_kind = "wzncc";
    trace.score = 0.67234; // 序列化按 json_number 保留 4 位
    trace.threshold = 0.68;
    trace.passed = passed;
    trace.accepted = accepted;
    trace.reason = passed ? "fixture_passed" : "fixture_failed";
    trace.cell = kCell;
    trace.page = -1;
    trace.box = common::Rect{10, 20, 12, 10};
    return trace;
}

std::string read_bytes(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

measure::StaffSymbols make_symbols(int index, std::vector<measure::DecisionTrace> trace) {
    measure::StaffSymbols symbols;
    symbols.index = index;
    symbols.decision_trace = std::move(trace);
    return symbols;
}

measure::MeasureCell make_rest_cell(int index, std::vector<measure::DecisionTrace> trace) {
    measure::MeasureCell cell;
    measure::RestData rests;
    rests.index = index;
    rests.decision_trace = std::move(trace);
    cell.rests = std::move(rests);
    return cell;
}

void check_entry_keys(const common::Json& entry) {
    for (const char* key : {"rule_id", "rule", "scope", "target", "evidence", "check_kind", "score",
                            "threshold", "passed", "accepted", "reason", "cell", "page", "box"}) {
        CHECK(entry.contains(key));
    }
}

// 预算与规则声明同源（不钉死数值/顺序）：key 集合一致、正数、只观测不截断。
void check_budgets(const common::Json& file, const char* scope) {
    REQUIRE(file.contains("rule_budgets"));
    const common::Json& budgets = file.at("rule_budgets");
    std::vector<std::string> declared;
    for (const detail::RuleBudgetDeclaration& entry : detail::kRuleBudgetDeclarations) {
        if (std::string(entry.scope) == scope) {
            declared.emplace_back(entry.rule_id);
        }
    }
    REQUIRE(budgets.size() == declared.size());
    std::vector<std::string> actual;
    for (const auto& budget : budgets) {
        const std::string id = budget.at("rule_id").get<std::string>();
        actual.push_back(id);
        CHECK(std::find(declared.begin(), declared.end(), id) != declared.end());
        CHECK(id.rfind(std::string(scope) + ".", 0) == 0);
        CHECK(budget.at("budget_per_page").get<int>() > 0);
        CHECK_FALSE(budget.at("enforced").get<bool>());
        CHECK_FALSE(budget.at("budget_source").get<std::string>().empty());
    }
    std::sort(actual.begin(), actual.end());
    std::sort(declared.begin(), declared.end());
    CHECK(actual == declared);
}

} // namespace

TEST_CASE("decision trace: 旧 staff.json/rests.json 不含 trace 字段，trace 另写独立文件",
          "[measure][staff][rest][trace][dump]") {
    // rest TAB 不可用检查经 read_rests 写进 RestData（accepted 按是否有休止输出）。
    skeleton::MeasureInput crop = make_crop(140, 110, {10.0f, 30.0f, 50.0f, 70.0f, 90.0f});
    measure::MeasureData tab;
    tab.abstain = measure::Abstain{"missing_tab_lines"};
    const measure::Result<measure::RestData> read =
        measure::read_rests(crop, tab, measure::RestOptions{});
    REQUIRE(read);
    const measure::RestData& data = read.value();
    REQUIRE(data.decision_trace.size() == 1);
    const measure::DecisionTrace& trace = data.decision_trace.front();
    CHECK(trace.scope == "rest");
    CHECK(trace.check_kind == "tab_abstain");
    CHECK(trace.passed);
    CHECK(trace.accepted == !data.rests.empty()); // 空白裁片无 rest 输出：检查未改变结果
    CHECK_FALSE(trace.reason.empty());
    CHECK(trace.cell == kCell);
    CHECK(trace.page == -1);
    CHECK_FALSE(trace.box.has_value());

    const fs::path dir = measure::test::make_temp_dir("aiaomr_decision_trace_dump");
    std::error_code ignored;

    std::vector<measure::StaffSymbols> all;
    all.push_back(make_symbols(3, {make_trace("head.check.solid_interior", true, true)}));
    all.push_back(make_symbols(1, {make_trace("head.check.solid_interior", false, false),
                                   make_trace("head.placement.offstaff_tolerance", true, true)}));
    // 旧 JSON 序列化不含 decision_trace（字节兼容）。
    CHECK_FALSE(measure::to_json(all[0]).contains("decision_trace"));

    REQUIRE(measure::dump_staff(all, common::DumpOptions{dir, false, true}));
    const auto staff_json = common::parse_json_file(dir / "staff.json");
    REQUIRE(staff_json.ok());
    CHECK(staff_json.value().at("schema_version").get<int>() == 5);
    for (const auto& cell : staff_json.value().at("cells")) {
        CHECK_FALSE(cell.contains("decision_trace"));
    }
    const auto head_trace = common::parse_json_file(dir / "head_decision_trace.json");
    REQUIRE(head_trace.ok());
    const common::Json& h = head_trace.value();
    CHECK(h.at("schema_version").get<int>() == 2);
    CHECK(h.at("layer").get<std::string>() == "measure");
    CHECK(h.at("scope").get<std::string>() == "head");
    CHECK(h.at("summary").at("cells").get<int>() == 2);
    CHECK(h.at("summary").at("trace_entries").get<int>() == 3);
    REQUIRE(h.at("cells").size() == 2);
    CHECK(h.at("cells")[0].at("index").get<int>() == 1); // 按 index 升序
    CHECK(h.at("cells")[1].at("index").get<int>() == 3);
    const auto& head_entries = h.at("cells")[0].at("decision_trace");
    REQUIRE(head_entries.size() == 2);
    for (const auto& entry : head_entries) {
        check_entry_keys(entry);
    }
    const common::Json& first = head_entries[0];
    CHECK(first.at("score").get<double>() == Catch::Approx(0.6723));
    CHECK(first.at("threshold").get<double>() == Catch::Approx(0.68));
    CHECK_FALSE(first.at("passed").get<bool>());
    CHECK_FALSE(first.at("accepted").get<bool>());
    CHECK(first.at("cell").get<int>() == kCell);
    CHECK(first.at("page").get<int>() == -1);
    REQUIRE(first.at("box").size() == 4);
    CHECK(first.at("box")[0].get<int>() == 10);
    CHECK(first.at("box")[1].get<int>() == 20);
    CHECK(first.at("box")[2].get<int>() == 12);
    CHECK(first.at("box")[3].get<int>() == 10);
    check_budgets(h, "head");

    // 同一输入两次写出逐字节一致。
    const std::string staff_first = read_bytes(dir / "staff.json");
    const std::string trace_first = read_bytes(dir / "head_decision_trace.json");
    REQUIRE(measure::dump_staff(all, common::DumpOptions{dir, false, true}));
    CHECK(staff_first == read_bytes(dir / "staff.json"));
    CHECK(trace_first == read_bytes(dir / "head_decision_trace.json"));

    // rests.json 同样保持旧 schema/字段；rest trace 独立文件按 index 排序。
    measure::MeasureResult result;
    result.cells.push_back(
        make_rest_cell(2, {make_trace("rest.template.extra_hook_gate", true, true),
                           make_trace("rest.check.tab_unavailable", true, false)}));
    result.cells.push_back(make_rest_cell(1, {}));
    CHECK_FALSE(measure::to_json(*result.cells[0].rests).contains("decision_trace"));
    const fs::path rest_dir = dir / "rest";
    REQUIRE(
        measure::dump_rests(result, common::DumpOptions{rest_dir, false, true}, "with_templates"));
    const auto rests_json = common::parse_json_file(rest_dir / "rests.json");
    REQUIRE(rests_json.ok());
    CHECK(rests_json.value().at("schema_version").get<int>() == 1);
    CHECK_FALSE(rests_json.value().at("rests")[0].contains("decision_trace"));
    const auto rest_trace = common::parse_json_file(rest_dir / "rest_decision_trace.json");
    REQUIRE(rest_trace.ok());
    const common::Json& r = rest_trace.value();
    CHECK(r.at("schema_version").get<int>() == 2);
    CHECK(r.at("layer").get<std::string>() == "measure");
    CHECK(r.at("scope").get<std::string>() == "rest");
    CHECK(r.at("summary").at("cells").get<int>() == 1);
    CHECK(r.at("summary").at("trace_entries").get<int>() == 2);
    REQUIRE(r.at("cells").size() == 1);
    CHECK(r.at("cells")[0].at("index").get<int>() == 2);
    const auto& rest_entries = r.at("cells")[0].at("decision_trace");
    REQUIRE(rest_entries.size() == 2);
    int rest_accepted = 0;
    for (const auto& entry : rest_entries) {
        check_entry_keys(entry);
        rest_accepted += entry.at("accepted").get<bool>() ? 1 : 0;
    }
    CHECK(rest_accepted == 1); // 同一 cell 内 accepted 由最终保留回填
    check_budgets(r, "rest");
    const std::string rests_first = read_bytes(rest_dir / "rests.json");
    const std::string rest_trace_first = read_bytes(rest_dir / "rest_decision_trace.json");
    REQUIRE(
        measure::dump_rests(result, common::DumpOptions{rest_dir, false, true}, "with_templates"));
    CHECK(rests_first == read_bytes(rest_dir / "rests.json"));
    CHECK(rest_trace_first == read_bytes(rest_dir / "rest_decision_trace.json"));

    // json=false 不写任何 JSON/trace 文件。
    const fs::path off_dir = dir / "off";
    REQUIRE(measure::dump_staff(all, common::DumpOptions{off_dir, false, false}));
    REQUIRE(measure::dump_rests(result, common::DumpOptions{off_dir, false, false}));
    CHECK_FALSE(fs::exists(off_dir / "head_decision_trace.json"));
    CHECK_FALSE(fs::exists(off_dir / "rest_decision_trace.json"));
    fs::remove_all(dir, ignored);
}
