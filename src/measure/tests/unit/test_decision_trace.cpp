// B6：head/rest decision trace 只观测路径单测（不改判定/阈值）：
// refine 回填 accepted、off-staff 容差 override、rest TAB 不可用 override、
// B6-2 删除规则的净删回归（rest WZNCC rescue 不再补收）、trace 文件 schema/确定性/
// 旧 JSON 字节兼容、rule_budgets 声明（enforced=false）。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "../../staff/head/head_scan.hpp"
#include "../../staff/head/internal.hpp"
#include "../../staff/rest/rest_template.hpp"
#include "../../staff/symbols/internal.hpp"
#include "../../internal/template_match.hpp"

namespace trace_fixture {
#include "../../staff/rest/rest_template_data.inc"
}

namespace common = aiaomr::common;
namespace fs = std::filesystem;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;
namespace headscan = aiaomr::measure::detail::headscan;
namespace staff = aiaomr::measure::detail::staff;
namespace rest = aiaomr::measure::detail::rest;
namespace templ = aiaomr::measure::detail::templ;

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
    trace.rescue_kind = "wzncc";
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

headscan::RawNoteHead raw_head(int x, int y, int w, int h, double weighted_ncc = 0.9) {
    headscan::RawNoteHead raw;
    raw.box = common::Rect{x, y, w, h};
    raw.cx = static_cast<float>(x) + w / 2.0f;
    raw.cy = static_cast<float>(y) + h / 2.0f;
    raw.width_deg = w / kDeg;
    raw.height_deg = h / kDeg;
    raw.aspect = std::max(raw.width_deg, raw.height_deg) / std::min(raw.width_deg, raw.height_deg);
    raw.circularity = 0.9;
    raw.raw_ncc = 0.6;
    raw.weighted_ncc = weighted_ncc;
    raw.fill_kind = measure::NoteHeadFill::kFilled;
    return raw;
}

fs::path writable_temp_dir(const std::string& name) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string unique = name + "_" + std::to_string(stamp);
    std::vector<fs::path> bases;
    std::error_code ec;
    if (const fs::path base = fs::temp_directory_path(ec); !ec) {
        bases.push_back(base);
    }
    bases.push_back(fs::current_path(ec));
    for (const fs::path& base : bases) {
        const fs::path candidate = base / unique;
        std::error_code create_error;
        fs::create_directories(candidate, create_error);
        if (!create_error) {
            return candidate;
        }
    }
    return {};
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

} // namespace

TEST_CASE("decision trace: head refine 回填 accepted 并保留被拒候选负样例",
          "[measure][staff][trace]") {
    skeleton::MeasureInput crop = make_crop(280, 190, {60.0f, 80.0f, 100.0f, 120.0f, 140.0f});
    const cv::Mat ink = cv::Mat::zeros(crop.image.height, crop.image.width, CV_32F);
    const staff::NoteGrid grid = staff::build_note_grid(crop.staff_lines, kDeg, crop.image.height);
    // 谱内候选（cy=100 落中线）：不触发 off-staff override，只验证 raw trace 的 accepted 回填。
    headscan::RawNoteHead kept = raw_head(87, 89, 26, 22);
    kept.traces.push_back(make_trace("head.rescue.solid_interior", true, false));
    kept.traces.push_back(make_trace("head.rescue.solid_offstaff", false, false));
    headscan::RawNoteHead dropped = raw_head(40, 100, 10, 10);
    dropped.traces.push_back(make_trace("head.rescue.solid_interior", true, false));

    measure::StaffSymbols result;
    const std::vector<measure::NoteHead> heads = staff::refine_noteheads(
        crop, kDeg, ink, {kept, dropped}, grid, measure::StaffSymbolOptions{}, result);
    REQUIRE(heads.size() == 1);
    REQUIRE(result.decision_trace.size() == 3);
    const measure::DecisionTrace& kept_pass = result.decision_trace[0];
    CHECK(kept_pass.rule_id == "head.rescue.solid_interior");
    CHECK(kept_pass.passed);
    CHECK(kept_pass.accepted); // 规则通过且候选存活 → hit
    CHECK(kept_pass.cell == kCell);
    CHECK(kept_pass.page == -1);
    const measure::DecisionTrace& kept_fail = result.decision_trace[1];
    CHECK(kept_fail.rule_id == "head.rescue.solid_offstaff");
    CHECK_FALSE(kept_fail.passed);
    CHECK(kept_fail.accepted); // 候选存活但本规则未放行：passed&&accepted 才算 hit
    const measure::DecisionTrace& dropped_trace = result.decision_trace[2];
    CHECK(dropped_trace.rule_id == "head.rescue.solid_interior");
    CHECK(dropped_trace.passed);
    CHECK_FALSE(dropped_trace.accepted); // 被网格容差淘汰 → 负样例
    CHECK(dropped_trace.reason.find("candidate_not_retained") != std::string::npos);
}

TEST_CASE("decision trace: off-staff 容差 override 仅在有独立证据时记录",
          "[measure][staff][trace][offstaff]") {
    skeleton::MeasureInput crop = make_crop(280, 260, {140.0f, 160.0f, 180.0f, 200.0f, 220.0f});
    const cv::Mat ink = cv::Mat::zeros(crop.image.height, crop.image.width, CV_32F);
    const staff::NoteGrid grid = staff::build_note_grid(crop.staff_lines, kDeg, crop.image.height);

    headscan::RawNoteHead rescued = raw_head(182, 67, 36, 36, 0.9);
    measure::StaffSymbols result;
    const std::vector<measure::NoteHead> heads = staff::refine_noteheads(
        crop, kDeg, ink, {rescued}, grid, measure::StaffSymbolOptions{}, result);
    REQUIRE(heads.size() == 1);
    REQUIRE(result.decision_trace.size() == 1);
    const measure::DecisionTrace& trace = result.decision_trace[0];
    CHECK(trace.rule_id == "head.override.offstaff_tolerance");
    CHECK(trace.scope == "head");
    CHECK(trace.rescue_kind == "off_staff_tolerance");
    CHECK(trace.evidence == "weighted_zncc+grid_gap");
    CHECK(trace.passed);
    CHECK(trace.accepted);
    CHECK(trace.score == Catch::Approx(0.9));
    CHECK(trace.threshold ==
          Catch::Approx(measure::StaffSymbolOptions{}.noteheads.off_staff_min_evidence));
    CHECK(trace.cell == kCell);
    CHECK(trace.page == -1);
    REQUIRE(trace.box.has_value());
    CHECK(trace.box->x == 182);
    CHECK(trace.box->y == 67);

    // WZNCC 证据不足（<0.78）：不放宽容差，候选被拒；不产生 override trace。
    headscan::RawNoteHead weak = raw_head(182, 67, 36, 36, 0.5);
    measure::StaffSymbols rejected;
    const std::vector<measure::NoteHead> none = staff::refine_noteheads(
        crop, kDeg, ink, {weak}, grid, measure::StaffSymbolOptions{}, rejected);
    CHECK(none.empty());
    CHECK(rejected.decision_trace.empty());
    bool offstaff_evidence = false;
    for (const measure::Evidence& evidence : rejected.evidence) {
        if (evidence.kind == "notehead_off_staff") {
            offstaff_evidence = true;
        }
    }
    CHECK(offstaff_evidence);
}

TEST_CASE("B6-2: rest 模板 raw 门失败后不再走 WZNCC rescue（已净删）",
          "[measure][staff][rest][trace]") {
    const double scale = kDeg / 17.0;
    const int w = std::max(3, static_cast<int>(std::lround(trace_fixture::kQuarterW * scale)));
    const int h = std::max(3, static_cast<int>(std::lround(trace_fixture::kQuarterH * scale)));
    const std::vector<std::vector<uint8_t>> tmpl = templ::resample_template(
        trace_fixture::kQuarterRows, trace_fixture::kQuarterW, trace_fixture::kQuarterH, w, h);
    const int x0 = 30;
    const int y0 = 20;
    cv::Mat binary(140, 130, CV_8U, cv::Scalar(0));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (tmpl[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] != 0) {
                binary.at<uint8_t>(y0 + y, x0 + x) = 255;
            }
        }
    }
    // 在远离模板墨迹（Chebyshev 距离 >3px，等价旧 WZNCC 权重为 0 的区域；避开首尾各
    // 2 行）加墨：raw 形状门因 precision 下降而失败，但 coverage/precision 仍满足旧
    // WZNCC rescue 的前置门；左右各补 1 列落在 x±1 的错位窗口里，使错位窗口也过不了
    // raw 门。旧实现会用加权 ZNCC>=0.82 补收，B6-2 删除该零命中 rescue 后必须返回空。
    const auto near_template = [&tmpl](int x, int y) {
        for (int dy = -3; dy <= 3; ++dy) {
            for (int dx = -3; dx <= 3; ++dx) {
                const int yy = y + dy;
                const int xx = x + dx;
                if (yy >= 0 && yy < static_cast<int>(tmpl.size()) && xx >= 0 &&
                    xx < static_cast<int>(tmpl[static_cast<std::size_t>(yy)].size()) &&
                    tmpl[static_cast<std::size_t>(yy)][static_cast<std::size_t>(xx)] != 0) {
                    return true;
                }
            }
        }
        return false;
    };
    for (int y = 2; y < h - 2; ++y) {
        for (int x = 0; x < w; ++x) {
            if (!near_template(x, y)) {
                binary.at<uint8_t>(y0 + y, x0 + x) = 255;
            }
        }
        binary.at<uint8_t>(y0 + y, x0 - 1) = 255;
        binary.at<uint8_t>(y0 + y, x0 + w) = 255;
    }
    const templ::TemplateScore raw = templ::score_at(binary, tmpl, x0, y0);
    REQUIRE_FALSE(templ::accepts(raw));
    REQUIRE(raw.coverage >= 0.80);
    REQUIRE(raw.precision >= 0.55);
    const std::vector<templ::TemplateScore> hits =
        templ::scan_line(binary, tmpl, y0 + h / 2, true, false);
    CHECK(hits.empty());
}

TEST_CASE("decision trace: rest TAB 不可用 override 写入 RestData",
          "[measure][staff][rest][trace]") {
    skeleton::MeasureInput crop = make_crop(140, 110, {10.0f, 30.0f, 50.0f, 70.0f, 90.0f});
    measure::MeasureData tab;
    tab.abstain = measure::Abstain{"missing_tab_lines"};
    const measure::Result<measure::RestData> read =
        measure::read_rests(crop, tab, measure::RestOptions{});
    REQUIRE(read);
    const measure::RestData& data = read.value();
    const auto found =
        std::find_if(data.decision_trace.begin(), data.decision_trace.end(), [](const auto& item) {
            return item.rule_id == "rest.override.tab_unavailable";
        });
    REQUIRE(found != data.decision_trace.end());
    CHECK(found->scope == "rest");
    CHECK(found->rescue_kind == "override_tab_unavailable");
    CHECK(found->passed);
    CHECK_FALSE(found->accepted); // 空白裁片无 rest 输出：override 未改变结果
    CHECK(found->cell == kCell);
    CHECK(found->page == -1);
    CHECK_FALSE(found->box.has_value());
}

TEST_CASE("decision trace: 旧 staff.json/rests.json 不含 trace 字段，trace 另写独立文件",
          "[measure][staff][rest][trace][dump]") {
    const fs::path dir = writable_temp_dir("aiaomr_decision_trace_dump");
    REQUIRE_FALSE(dir.empty());
    std::error_code ignored;

    std::vector<measure::StaffSymbols> all;
    all.push_back(make_symbols(3, {make_trace("head.rescue.solid_interior", true, true)}));
    all.push_back(make_symbols(1, {make_trace("head.rescue.solid_interior", false, false),
                                   make_trace("head.override.offstaff_tolerance", true, true)}));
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
    CHECK(h.at("schema_version").get<int>() == 1);
    CHECK(h.at("layer").get<std::string>() == "measure");
    CHECK(h.at("scope").get<std::string>() == "head");
    CHECK(h.at("summary").at("cells").get<int>() == 2);
    CHECK(h.at("summary").at("trace_entries").get<int>() == 3);
    REQUIRE(h.at("cells").size() == 2);
    CHECK(h.at("cells")[0].at("index").get<int>() == 1); // 按 index 升序
    CHECK(h.at("cells")[1].at("index").get<int>() == 3);
    const common::Json& first = h.at("cells")[0].at("decision_trace")[0];
    REQUIRE(h.at("cells")[0].at("decision_trace").size() == 2);
    CHECK(first.at("rule_id").get<std::string>() == "head.rescue.solid_interior");
    CHECK(first.at("rule").get<std::string>() == "fixture rule");
    CHECK(first.at("scope").get<std::string>() == "head");
    CHECK(first.at("target").get<std::string>() == "notehead.filled");
    CHECK(first.at("evidence").get<std::string>() == "weighted_zncc");
    CHECK(first.at("rescue_kind").get<std::string>() == "wzncc");
    CHECK(first.at("score").get<double>() == Catch::Approx(0.6723));
    CHECK(first.at("threshold").get<double>() == Catch::Approx(0.68));
    CHECK(first.at("passed").get<bool>() == false);
    CHECK(first.at("accepted").get<bool>() == false);
    CHECK(first.at("reason").get<std::string>() == "fixture_failed");
    CHECK(first.at("cell").get<int>() == kCell);
    CHECK(first.at("page").get<int>() == -1);
    REQUIRE(first.at("box").size() == 4);
    CHECK(first.at("box")[0].get<int>() == 10);
    CHECK(first.at("box")[1].get<int>() == 20);
    CHECK(first.at("box")[2].get<int>() == 12);
    CHECK(first.at("box")[3].get<int>() == 10);

    // B6-2：顶层 rule_budgets 只含保留规则（enforced=false，budget 为 observed_max）。
    REQUIRE(h.contains("rule_budgets"));
    REQUIRE(h.at("rule_budgets").size() == 6);
    bool budget_checked = false;
    for (const auto& budget : h.at("rule_budgets")) {
        CHECK(budget.at("enforced").get<bool>() == false);
        CHECK(budget.at("budget_per_page").get<int>() > 0);
        CHECK(budget.at("budget_source").get<std::string>().find("observed_max") !=
              std::string::npos);
        const std::string rule_id = budget.at("rule_id").get<std::string>();
        CHECK(rule_id.rfind("head.", 0) == 0);
        for (const char* removed :
             {"head.rescue.solid_wzncc", "head.rescue.hollow_wzncc",
              "head.rescue.hollow_geometry_fallback", "head.rescue.hollow_aspect"}) {
            CHECK(rule_id != removed);
        }
        if (rule_id == "head.rescue.solid_interior") {
            CHECK(budget.at("budget_per_page").get<int>() == 24326);
            budget_checked = true;
        }
    }
    CHECK(budget_checked);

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
                           make_trace("rest.override.tab_unavailable", true, false)}));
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
    CHECK(r.at("schema_version").get<int>() == 1);
    CHECK(r.at("scope").get<std::string>() == "rest");
    CHECK(r.at("summary").at("cells").get<int>() == 1);
    CHECK(r.at("summary").at("trace_entries").get<int>() == 2);
    REQUIRE(r.at("cells").size() == 1);
    CHECK(r.at("cells")[0].at("index").get<int>() == 2);
    CHECK(r.at("cells")[0].at("decision_trace")[0].at("rule_id").get<std::string>() ==
          "rest.template.extra_hook_gate");
    CHECK(r.at("cells")[0].at("decision_trace")[1].at("accepted").get<bool>() == false);
    REQUIRE(r.contains("rule_budgets"));
    REQUIRE(r.at("rule_budgets").size() == 2);
    for (const auto& budget : r.at("rule_budgets")) {
        CHECK(budget.at("enforced").get<bool>() == false);
        CHECK(budget.at("budget_per_page").get<int>() > 0);
        const std::string rule_id = budget.at("rule_id").get<std::string>();
        CHECK(rule_id != "rest.rescue.template_wzncc");
        CHECK(rule_id != "rest.template.blocked");
    }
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
