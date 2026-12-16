// A2：measure public 阶段编排 read_measure_cells / read_staff_cells 的契约测试。
// 覆盖：多小节休止（不读 TAB/休止、audit skipped）、无 TAB 语义保持、audit 调度、
// 整格失败可观测（cell/measure.json/汇总）、staff 多小节跳过与失败 warning、多行 staff 行选择。
// 合成裁片只作最小输入形状（空白/谱线），不是页面样本，不调 TAB 判定。
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace skeleton = aiaomr::skeleton;

namespace {

common::Image white_image(int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 1;
    image.pixels.assign(static_cast<std::size_t>(width) * height, 245);
    return image;
}

skeleton::MeasureCrop make_crop(int index) {
    skeleton::MeasureCrop crop;
    crop.index = index;
    crop.deg = 20.0f;
    crop.image = white_image(160, 120);
    crop.tab_lines = {20.0f, 40.0f, 60.0f, 80.0f};
    crop.staff_lines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    return crop;
}

measure::MeasureCellInput input_of(const skeleton::MeasureCrop& crop) {
    return {crop.time_beats, crop.time_beat_type, crop.multi_rest_count};
}

skeleton::SkeletonResult make_skeleton(int strings, std::vector<skeleton::MeasureCrop> crops) {
    skeleton::SkeletonResult result;
    result.meta.string_count = strings;
    result.measures = std::move(crops);
    return result;
}

// 5 条谱线的合成带（每 20px 一条），只供 staff 读取编排测试。
common::Image staff_image(int width, int height, int top, int spacing) {
    common::Image image = white_image(width, height);
    for (int line = 0; line < 5; ++line) {
        const int y = top + line * spacing;
        for (int x = 0; x < width; ++x) {
            if (y >= 0 && y < height) {
                image.row(y)[x] = 30;
            }
            if (y + 1 >= 0 && y + 1 < height) {
                image.row(y + 1)[x] = 30;
            }
        }
    }
    return image;
}

void plot(common::Image& image, int x, int y) {
    if (x >= 0 && y >= 0 && x < image.width && y < image.height) {
        image.row(y)[x] = 30;
    }
}

void fill_ellipse(common::Image& image, double cx, double cy, double a, double b,
                  double angle_deg) {
    const double theta = angle_deg * 3.14159265358979323846 / 180.0;
    const double cs = std::cos(theta);
    const double sn = std::sin(theta);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const double dx = x - cx;
            const double dy = y - cy;
            const double lx = dx * cs + dy * sn;
            const double ly = -dx * sn + dy * cs;
            if (lx * lx / (a * a) + ly * ly / (b * b) <= 1.0) {
                plot(image, x, y);
            }
        }
    }
}

bool has_head_near(const measure::StaffSymbols& symbols, double cx, double cy) {
    for (const measure::NoteHead& head : symbols.noteheads) {
        if (std::hypot(head.cx - cx, head.cy - cy) <= 9.0) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("A2 read_measure_cells: 多小节休止格不读 TAB/休止，audit 记 skipped",
          "[measure][cells][multirest]") {
    skeleton::MeasureCrop normal = make_crop(1);
    skeleton::MeasureCrop multi = make_crop(2);
    multi.multi_rest_count = 3;
    // 若误读多小节格会立刻失败（空图/deg=0/无 TAB 线），用失败可观测性反向证明未读。
    multi.image = {};
    multi.deg = 0.0f;
    multi.tab_lines.clear();
    multi.staff_lines.clear();
    const skeleton::SkeletonResult skeleton =
        make_skeleton(4, {std::move(normal), std::move(multi)});
    std::vector<measure::MeasureCellInput> inputs;
    inputs.reserve(skeleton.measures.size());
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        inputs.push_back(input_of(crop));
    }
    const auto result = measure::read_measure_cells(skeleton, inputs, {});
    REQUIRE(result.ok());
    const std::vector<measure::MeasureCell>& cells = result.value().cells;
    REQUIRE(cells.size() == 2);

    const measure::MeasureCell& first = cells.at(0);
    CHECK(first.read_attempted);
    REQUIRE(first.measure.has_value());
    REQUIRE(first.measure->abstain.has_value());
    CHECK(first.measure->abstain->reason == "blank_crop");
    CHECK(first.rests.has_value());
    CHECK_FALSE(first.audit.has_value());
    CHECK(first.audit_state == measure::CellAuditState::kNotRequested);
    CHECK(first.failures.empty());

    const measure::MeasureCell& rest_cell = cells.at(1);
    CHECK_FALSE(rest_cell.read_attempted);
    REQUIRE(rest_cell.measure.has_value());
    CHECK(rest_cell.measure->index == 2);
    CHECK(rest_cell.measure->columns.empty());
    CHECK_FALSE(rest_cell.measure->abstain.has_value());
    CHECK(rest_cell.measure->warnings.empty());
    REQUIRE(rest_cell.rests.has_value());
    CHECK(rest_cell.rests->index == 2);
    CHECK(rest_cell.rests->rests.empty());
    REQUIRE(rest_cell.audit.has_value());
    CHECK(rest_cell.audit->index == 2);
    REQUIRE(rest_cell.audit->warnings.size() == 1);
    CHECK(rest_cell.audit->warnings[0].code == "audit_skipped_multi_rest");
    CHECK(rest_cell.audit_state == measure::CellAuditState::kSkippedMultiRest);
    CHECK(rest_cell.failures.empty());

    const measure::MeasureSummary summary = measure::summarize(result.value());
    // 多小节休止格仍有空 MeasureData（columns=[]），按旧 summary.cells 口径计入成功格。
    CHECK(summary.cells == 2);
    CHECK(summary.abstained == 1);
    CHECK(summary.rests == 0);
    CHECK(summary.failures == 0);
    CHECK(summary.audit_warnings == 1);
    // 无整格/子步骤失败：旧 measure.json 字节形状不变（不出现 cell_failures 键）。
    CHECK_FALSE(measure::to_json(result.value()).contains("cell_failures"));
}

TEST_CASE("A2 read_measure_cells: 无 TAB 行保持 tab_row_missing 语义（非 abstain/非失败）",
          "[measure][cells][notab]") {
    const skeleton::SkeletonResult skeleton = make_skeleton(0, {make_crop(1)});
    const std::vector<measure::MeasureCellInput> inputs = {input_of(skeleton.measures.front())};
    measure::MeasureCellsOptions options;
    const auto result = measure::read_measure_cells(skeleton, inputs, options);
    REQUIRE(result.ok());
    REQUIRE(result.value().cells.size() == 1);
    const measure::MeasureCell& cell = result.value().cells.front();
    REQUIRE(cell.measure.has_value());
    CHECK(cell.measure->columns.empty());
    CHECK_FALSE(cell.measure->abstain.has_value());
    CHECK(cell.measure->time_beats == 0);
    CHECK(cell.measure->time_beat_type == 0);
    REQUIRE(cell.measure->warnings.size() == 1);
    CHECK(cell.measure->warnings[0].code == "tab_row_missing");
    CHECK_FALSE(cell.read_attempted);
    CHECK(cell.rests.has_value());
    CHECK_FALSE(cell.audit.has_value());
    CHECK(cell.audit_state == measure::CellAuditState::kNotRequested);
    CHECK(cell.failures.empty());
    CHECK(measure::summarize(result.value()).cells == 1);
    CHECK(measure::summarize(result.value()).abstained == 0);

    const common::Json json = measure::to_json(result.value());
    REQUIRE(json.at("measures").size() == 1);
    CHECK_FALSE(json.at("measures").at(0).contains("time"));
    CHECK(json.at("measures").at(0).at("abstain").is_null());
    CHECK(json.at("measures").at(0).at("warnings").at(0).at("code") == "tab_row_missing");

    // audit 仍按 run_audit 调度：无 TAB 行不是整格失败，不能跳过审计。
    options.run_audit = true;
    const auto audited = measure::read_measure_cells(skeleton, inputs, options);
    REQUIRE(audited.ok());
    const measure::MeasureCell& audited_cell = audited.value().cells.front();
    REQUIRE(audited_cell.audit.has_value());
    CHECK(audited_cell.audit_state == measure::CellAuditState::kExecuted);
    CHECK(audited_cell.failures.empty());
}

TEST_CASE("A2 read_measure_cells: audit 仅 run_audit=true 执行（产品路径不跑）",
          "[measure][cells][audit]") {
    const skeleton::SkeletonResult skeleton = make_skeleton(4, {make_crop(1)});
    const std::vector<measure::MeasureCellInput> inputs = {input_of(skeleton.measures.front())};

    measure::MeasureCellsOptions quiet;
    const auto plain = measure::read_measure_cells(skeleton, inputs, quiet);
    REQUIRE(plain.ok());
    const measure::MeasureCell& quietly_read = plain.value().cells.front();
    CHECK(quietly_read.measure.has_value());
    CHECK_FALSE(quietly_read.audit.has_value());
    CHECK(quietly_read.audit_state == measure::CellAuditState::kNotRequested);
    CHECK(quietly_read.audit_ms == 0.0);
    CHECK(quietly_read.failures.empty());
    CHECK_FALSE(measure::to_json(plain.value()).contains("cell_failures"));

    measure::MeasureCellsOptions with_audit;
    with_audit.run_audit = true;
    const auto audited = measure::read_measure_cells(skeleton, inputs, with_audit);
    REQUIRE(audited.ok());
    const measure::MeasureCell& audited_cell = audited.value().cells.front();
    REQUIRE(audited_cell.audit.has_value());
    CHECK(audited_cell.audit_state == measure::CellAuditState::kExecuted);
    CHECK(audited_cell.failures.empty());
    CHECK(measure::summarize(audited.value()).audit_warnings ==
          static_cast<int>(audited_cell.audit->warnings.size()));
    // audit 不进 measure.json：跑不跑审计都不改变 measure.json 字节。
    CHECK(common::write_json_string(measure::to_json(plain.value())) ==
          common::write_json_string(measure::to_json(audited.value())));
}

TEST_CASE("A2 read_measure_cells: 整格 TAB 失败不静默丢，进入 cell/dump/汇总",
          "[measure][cells][failure]") {
    skeleton::MeasureCrop broken = make_crop(2);
    broken.tab_lines = {20.0f}; // 只有 1 条 TAB 线 → missing_tab_lines Error
    const skeleton::SkeletonResult skeleton = make_skeleton(4, {make_crop(1), std::move(broken)});
    std::vector<measure::MeasureCellInput> inputs;
    inputs.reserve(skeleton.measures.size());
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        inputs.push_back(input_of(crop));
    }
    measure::MeasureCellsOptions options;
    options.run_audit = true;
    const auto read = measure::read_measure_cells(skeleton, inputs, options);
    REQUIRE(read.ok());
    const measure::MeasureResult& result = read.value();
    REQUIRE(result.cells.size() == 2);

    const measure::MeasureCell& failed = result.cells.at(1);
    CHECK_FALSE(failed.measure.has_value());
    CHECK_FALSE(failed.rests.has_value());
    CHECK_FALSE(failed.audit.has_value());
    CHECK(failed.read_attempted);
    CHECK(failed.audit_state == measure::CellAuditState::kSkippedCellFailure);
    CHECK(failed.index() == 2);
    REQUIRE(failed.failures.size() == 1);
    const measure::CellFailure& failure = failed.failures.front();
    CHECK(failure.index == 2);
    CHECK(failure.stage == "measure");
    CHECK(failure.code == "E_MEASURE_FAILED");
    CHECK(failure.message.find("missing_tab_lines") != std::string::npos);

    // 其余格不受影响。
    const measure::MeasureCell& good = result.cells.at(0);
    CHECK(good.measure.has_value());
    CHECK(good.failures.empty());
    CHECK(good.audit_state == measure::CellAuditState::kExecuted);
    REQUIRE(good.audit.has_value());

    const measure::MeasureSummary summary = measure::summarize(result);
    CHECK(summary.cells == 1);
    CHECK(summary.abstained == 1);
    CHECK(summary.failures == 1);
    CHECK(summary.audit_warnings == static_cast<int>(good.audit->warnings.size()));

    const common::Json json = measure::to_json(result);
    CHECK(json.at("schema_version").get<int>() == 2);
    CHECK(json.at("summary").at("cells").get<int>() == 1);
    REQUIRE(json.at("measures").size() == 1);
    CHECK(json.at("measures").at(0).at("index").get<int>() == 1);
    REQUIRE(json.at("cell_failures").size() == 1);
    const common::Json& item = json.at("cell_failures").at(0);
    CHECK(item.at("index").get<int>() == 2);
    CHECK(item.at("stage") == "measure");
    CHECK(item.at("code") == "E_MEASURE_FAILED");
    CHECK(item.at("message").get<std::string>().find("missing_tab_lines") != std::string::npos);
    CHECK(measure::cell_failures_json(result) == json.at("cell_failures"));
    // rests/audit 的旧 dump 只收各自子结果：失败格不混入。
    CHECK(measure::to_json_rests(result).at("summary").at("cells").get<int>() == 1);
    CHECK(measure::to_json_audits(result).at("summary").at("cells").get<int>() == 1);
}

TEST_CASE("A2 read_measure_cells: 输入投影长度不匹配返回 Error；空投影=默认单小节",
          "[measure][cells][input]") {
    const skeleton::SkeletonResult skeleton = make_skeleton(4, {make_crop(1)});
    const std::vector<measure::MeasureCellInput> wrong(2);
    const auto bad = measure::read_measure_cells(skeleton, wrong, {});
    REQUIRE_FALSE(bad.ok());
    CHECK(bad.error().code == common::ErrorCode::kMeasureFailed);
    CHECK(bad.error().message.find("inputs size") != std::string::npos);

    const auto defaults = measure::read_measure_cells(skeleton, {}, {});
    REQUIRE(defaults.ok());
    REQUIRE(defaults.value().cells.size() == 1);
    REQUIRE(defaults.value().cells.front().measure.has_value());
    CHECK(defaults.value().cells.front().measure->time_beats == 0);
}

TEST_CASE("A2 read_measure_cells: rests 子步骤失败进 failures/warning，不阻断其它子结果",
          "[measure][cells][failure]") {
    skeleton::MeasureCrop crop = make_crop(1);
    // 5 条谱线但不是严格递增 → read_rests 返回 Error；TAB 与 audit 调度不受影响。
    crop.staff_lines = {10.0f, 20.0f, 20.0f, 40.0f, 50.0f};
    const skeleton::SkeletonResult skeleton = make_skeleton(4, {crop});
    const std::vector<measure::MeasureCellInput> inputs = {input_of(crop)};
    const auto read = measure::read_measure_cells(skeleton, inputs, {});
    REQUIRE(read.ok());
    const measure::MeasureCell& cell = read.value().cells.front();
    REQUIRE(cell.measure.has_value());
    CHECK(cell.measure->abstain.has_value());
    REQUIRE(cell.rests.has_value());
    REQUIRE(cell.rests->warnings.size() == 1);
    CHECK(cell.rests->warnings[0].code == "rest_failed");
    REQUIRE(cell.failures.size() == 1);
    CHECK(cell.failures[0].index == 1);
    CHECK(cell.failures[0].stage == "rests");
    CHECK(cell.failures[0].code == "E_MEASURE_FAILED");
    CHECK(cell.failures[0].message.find("staff_lines not strictly increasing") !=
          std::string::npos);
    CHECK(cell.audit_state == measure::CellAuditState::kNotRequested);
    // failures 计数仍是 TAB 整格失败口径；子步骤失败只出现在 cell_failures 列表。
    const measure::MeasureSummary summary = measure::summarize(read.value());
    CHECK(summary.cells == 1);
    CHECK(summary.failures == 0);
    const common::Json json = measure::to_json(read.value());
    REQUIRE(json.contains("cell_failures"));
    REQUIRE(json.at("cell_failures").size() == 1);
    CHECK(json.at("cell_failures").at(0).at("index").get<int>() == 1);
    CHECK(json.at("cell_failures").at(0).at("stage") == "rests");
    CHECK(json.at("cell_failures").at(0).at("code") == "E_MEASURE_FAILED");
}

TEST_CASE("A2 read_staff_cells: 多小节跳过、整格失败记 warning 不阻断、耗时按格序",
          "[measure][staff][cells]") {
    skeleton::MeasureCrop multi = make_crop(1);
    multi.multi_rest_count = 2;
    multi.image = {};
    multi.deg = 0.0f;
    multi.tab_lines.clear();
    multi.staff_lines.clear();
    skeleton::MeasureCrop broken = make_crop(2);
    broken.deg = 0.0f;
    skeleton::MeasureCrop good = make_crop(3);
    good.image = staff_image(160, 120, 10, 20);
    good.tab_lines.clear();
    good.staff_lines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
    std::vector<skeleton::MeasureCrop> crops = {std::move(multi), std::move(broken),
                                                std::move(good)};
    std::vector<measure::MeasureCellInput> inputs;
    inputs.reserve(crops.size());
    for (const skeleton::MeasureCrop& crop : crops) {
        inputs.push_back(input_of(crop));
    }
    const skeleton::SkeletonResult skeleton = make_skeleton(4, std::move(crops));
    const auto read = measure::read_staff_cells(skeleton, inputs);
    REQUIRE(read.ok());
    const measure::StaffReadResult& stage = read.value();
    REQUIRE(stage.symbols.size() == 3);
    CHECK(stage.symbols[0].index == 1);
    CHECK(stage.symbols[0].noteheads.empty());
    CHECK(stage.symbols[0].warnings.empty());
    CHECK(stage.symbols[1].index == 2);
    REQUIRE(stage.symbols[1].warnings.size() == 1);
    CHECK(stage.symbols[1].warnings[0].code == "staff_symbols_failed");
    CHECK(stage.symbols[1].warnings[0].message.find("invalid deg") != std::string::npos);
    CHECK(stage.symbols[2].index == 3);
    CHECK(stage.symbols[2].warnings.empty());
    REQUIRE(stage.failures.size() == 1);
    CHECK(stage.failures[0].index == 2);
    CHECK(stage.failures[0].stage == "staff");
    CHECK(stage.failures[0].code == "E_MEASURE_FAILED");
    CHECK(stage.failures[0].message.find("invalid deg") != std::string::npos);
    CHECK(stage.cell_ms.size() == 2); // 多小节不记耗时；失败与成功都读了图

    // 空投影=全部单小节：多小节格被当单小节读图并显式失败（不静默）。
    const auto defaults = measure::read_staff_cells(skeleton, {});
    REQUIRE(defaults.ok());
    CHECK(defaults.value().failures.size() == 2);

    const std::vector<measure::MeasureCellInput> wrong(2);
    const auto bad = measure::read_staff_cells(skeleton, wrong);
    REQUIRE_FALSE(bad.ok());
    CHECK(bad.error().code == common::ErrorCode::kMeasureFailed);
    CHECK(bad.error().message.find("inputs size") != std::string::npos);
}

TEST_CASE("A2 read_staff_cells: staff 行选择按 rows 逐行读并合并（非 staff 行忽略）",
          "[measure][staff][cells][multirow]") {
    constexpr int kWidth = 280;
    constexpr int kHeight = 420;
    constexpr double kDeg = 20.0;
    const int top1 = 60;
    const int top2 = 280;
    common::Image image = white_image(kWidth, kHeight);
    for (const int top : {top1, top2}) {
        for (int line = 0; line < 5; ++line) {
            const int y = top + static_cast<int>(std::lround(line * kDeg));
            for (int x = 0; x < kWidth; ++x) {
                plot(image, x, y);
                plot(image, x, y + 1);
            }
        }
        // 实心符头（与 head_scan 合成带用例同参数；非页面样本）。
        fill_ellipse(image, 70.0, top + 50.0, 0.66 * kDeg, 0.66 * kDeg * 0.6, -35.0);
    }
    skeleton::MeasureCrop crop;
    crop.index = 1;
    crop.deg = static_cast<float>(kDeg);
    crop.image = image;
    const auto staff_row = [&crop](int top) {
        skeleton::MeasureRow row;
        row.kind = skeleton::RowKind::kStaff;
        row.box = common::Rect{0, top - 20, crop.image.width, 150};
        row.local_box = common::Rect{0, top - 20, crop.image.width, 150};
        row.lines = {20.0f, 40.0f, 60.0f, 80.0f, 100.0f};
        return row;
    };
    skeleton::MeasureRow number_row;
    number_row.kind = skeleton::RowKind::kNumber;
    number_row.box = common::Rect{0, 0, kWidth, 30};
    number_row.local_box = common::Rect{0, 0, kWidth, 30};
    number_row.lines = {10.0f, 20.0f};
    crop.rows = {number_row, staff_row(top1), staff_row(top2)};
    crop.staff_local_box = crop.rows[1].local_box;
    crop.staff_lines = crop.rows[1].lines;
    crop.staff_image = common::crop_region(image, crop.rows[1].local_box);

    const std::vector<measure::MeasureCellInput> inputs = {input_of(crop)};
    const skeleton::SkeletonResult skeleton = make_skeleton(4, {crop});
    const auto read = measure::read_staff_cells(skeleton, inputs);
    REQUIRE(read.ok());
    const measure::StaffReadResult& stage = read.value();
    REQUIRE(stage.symbols.size() == 1);
    CHECK(stage.failures.empty());
    const measure::StaffSymbols& merged = stage.symbols.front();
    CHECK(merged.index == 1);
    REQUIRE(merged.noteheads.size() == 2); // 两个 staff 行各 1 个；kNumber 行不参与
    CHECK(has_head_near(merged, 70.0, top1 + 50.0));
    CHECK(has_head_near(merged, 70.0, top2 + 50.0));
}
