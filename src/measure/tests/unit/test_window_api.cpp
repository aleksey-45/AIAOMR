// 页窗口 measure 编排等价性：同一骨架结果按 K 页窗口切分后逐窗口调用 read_staff_cells /
// read_measure_cells / read_measure_rows，拼接的 StaffReadResult / MeasureResult /
// StaffRowsReadResult 必须与整批单窗口数据一致（全局 index、窗口序）；覆盖多行 owned 行图、
// 多小节休止在窗口首尾、空行图回退本地现裁、inputs 长度校验。真实页 fixture 走 CLI 同口径
// 净化（purify_append 逐页）+ SkeletonSession 产窗口。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/row_spec.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../test_helpers.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace purify = aiaomr::purify;
namespace recognition = aiaomr::recognition;
namespace skeleton = aiaomr::skeleton;

namespace {

template <typename T> void append(std::vector<T>& to, const std::vector<T>& from) {
    to.insert(to.end(), from.begin(), from.end());
}

std::string text(const common::Json& json) {
    return common::write_json_string(json, false);
}

std::string failure_text(const std::vector<measure::CellFailure>& items) {
    common::Json array = common::Json::array();
    for (const measure::CellFailure& item : items) {
        array.push_back(common::Json{{"index", item.index},
                                     {"stage", item.stage},
                                     {"code", item.code},
                                     {"message", item.message}});
    }
    return text(array);
}

common::Json row_json(const measure::StaffRowSymbols& row) {
    common::Json node;
    node["index"] = row.index;
    node["row_index"] = row.row_index;
    node["staff"] = row.staff;
    node["track"] = row.track;
    node["instrument"] = static_cast<int>(row.instrument);
    node["transpose"] = row.transpose_semitones.has_value() ? common::Json(*row.transpose_semitones)
                                                            : common::Json(nullptr);
    node["clef"] = static_cast<int>(row.clef);
    node["key_fifths"] = row.key_fifths;
    node["key_explicit"] = row.key_explicit;
    node["target"] = row.target;
    node["symbols"] = measure::to_json(row.symbols);
    node["rests"] = row.rests.has_value() ? measure::to_json(*row.rests) : common::Json(nullptr);
    return node;
}

std::string rows_text(const std::vector<measure::StaffRowSymbols>& rows) {
    common::Json array = common::Json::array();
    for (const measure::StaffRowSymbols& row : rows)
        array.push_back(row_json(row));
    return text(array);
}

// 单格完整结果：measure/rests/audit 三类子结果 + failures +
// 运行期观测（read_attempted/audit_state）。
std::string cells_text(const std::vector<measure::MeasureCell>& cells) {
    measure::MeasureResult result;
    result.cells = cells;
    common::Json attempted = common::Json::array();
    common::Json states = common::Json::array();
    for (const measure::MeasureCell& cell : cells) {
        attempted.push_back(cell.read_attempted);
        states.push_back(static_cast<int>(cell.audit_state));
    }
    common::Json node;
    node["measures"] = measure::to_json(result);
    node["rests"] = measure::to_json_rests(result);
    node["audits"] = measure::to_json_audits(result);
    node["failures"] = measure::cell_failures_json(result);
    node["read_attempted"] = std::move(attempted);
    node["audit_state"] = std::move(states);
    return text(node);
}

std::vector<measure::MeasureCellInput> inputs_for(const skeleton::MeasureCropWindow& window) {
    std::vector<measure::MeasureCellInput> inputs;
    inputs.reserve(window.measures.size());
    for (const skeleton::MeasureCrop& crop : window.measures) {
        inputs.push_back({crop.time_beats, crop.time_beat_type, crop.multi_rest_count});
    }
    return inputs;
}

struct StaffOutput {
    std::vector<measure::StaffSymbols> symbols;
    std::vector<measure::StaffRowSymbols> rows;
    std::vector<measure::CellFailure> failures;
    std::vector<measure::CellFailure> row_failures;
    std::vector<measure::MeasureCell> cells;
    std::size_t read_cells{0}; // cell_ms 只记真正读图的格；只比数量（耗时值非数据）
};

StaffOutput read_windows(const skeleton::ScoreMeta& meta,
                         std::span<const skeleton::MeasureCropWindow> windows) {
    StaffOutput out;
    for (const skeleton::MeasureCropWindow& window : windows) {
        const std::vector<measure::MeasureCellInput> inputs = inputs_for(window);
        auto staff = measure::read_staff_cells(meta, window, inputs);
        REQUIRE(staff.ok());
        out.read_cells += staff.value().cell_ms.size();
        append(out.symbols, staff.value().symbols);
        append(out.rows, staff.value().rows);
        append(out.failures, staff.value().failures);
        append(out.row_failures, staff.value().row_failures);
        // 窗口内 staff 符号（全局 index）喂给同窗口 measure；拼接后必须等于整批只读一次。
        auto cells = measure::read_measure_cells(meta, window, inputs, {}, staff.value().symbols);
        REQUIRE(cells.ok());
        append(out.cells, cells.value().cells);
    }
    return out;
}

struct RowsOutput {
    std::vector<measure::StaffRowSymbols> rows;
    std::vector<measure::CellFailure> failures;
};

RowsOutput read_rows(const skeleton::ScoreMeta& meta,
                     std::span<const skeleton::MeasureCropWindow> windows) {
    RowsOutput out;
    for (const skeleton::MeasureCropWindow& window : windows) {
        auto read = measure::read_measure_rows(meta, window, inputs_for(window));
        REQUIRE(read.ok());
        append(out.rows, read.value().rows);
        append(out.failures, read.value().failures);
    }
    return out;
}

void check_staff_outputs_equal(const StaffOutput& full, const StaffOutput& split) {
    CHECK(text(measure::to_json_staff(full.symbols)) ==
          text(measure::to_json_staff(split.symbols)));
    CHECK(rows_text(full.rows) == rows_text(split.rows));
    CHECK(failure_text(full.failures) == failure_text(split.failures));
    CHECK(failure_text(full.row_failures) == failure_text(split.row_failures));
    CHECK(cells_text(full.cells) == cells_text(split.cells));
    CHECK(full.read_cells == split.read_cells);
    REQUIRE(full.cells.size() == split.cells.size());
    REQUIRE(full.symbols.size() == split.symbols.size());
    for (std::size_t i = 0; i < full.cells.size(); ++i) {
        CHECK(split.cells[i].index() == full.cells[i].index());
        CHECK(split.symbols[i].index == full.symbols[i].index);
    }
}

struct Fixture {
    skeleton::ScoreMeta meta;
    std::vector<skeleton::MeasureCropWindow> pages;
    std::vector<purify::PurifiedSystem> systems;
};

common::RowPlan piano_plan() {
    common::InstrumentPlan plan;
    common::InstrumentEntry entry;
    entry.instrument = common::Instrument::kPiano;
    entry.target = true;
    entry.staves.push_back(common::StaffEntry{common::RowKind::kStaff});
    entry.staves.push_back(common::StaffEntry{common::RowKind::kStaff});
    plan.instruments.push_back(std::move(entry));
    auto normalized = common::row_plan_from_instruments(plan);
    REQUIRE(normalized.ok());
    return normalized.take();
}

skeleton::SkeletonOptions skeleton_options(const common::RowPlan* plan) {
    skeleton::SkeletonOptions options;
    options.input_class = purify::PurifyClass::kP;
    if (plan != nullptr && plan->patterns.size() == 1) {
        for (const common::RowSpec& row : plan->patterns.front().rows) {
            if (row.disposition == common::RowDisposition::kKeep) {
                options.layout_rows.push_back(row.kind);
            }
        }
    }
    return options;
}

// 真实 P 单元：逐页 decode + purify_append（与 CLI class=P 流式同口径），SkeletonSession 每页
// 一窗（K=1）拿窗口；整批窗口与 K=2 窗口由这些页窗口合并（图像拷贝），不重跑骨架。
Fixture make_fixture(const std::string& unit, const common::RowPlan* plan, int expected_pages) {
    const std::filesystem::path root = measure::test::repo_root();
    REQUIRE_FALSE(root.empty());
    std::vector<std::filesystem::path> files;
    for (const auto& entry :
         std::filesystem::directory_iterator(root / "assessment" / unit / "images")) {
        if (entry.is_regular_file() && entry.path().extension() == ".png") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    REQUIRE(static_cast<int>(files.size()) == expected_pages);
    recognition::ImageProfile profile;
    profile.cls = recognition::InputClass::kP;
    profile.provider = "class-hint";
    profile.confidence = 1.0;
    if (plan != nullptr) {
        profile.row_plan = *plan;
        profile.rows = common::legacy_rows(profile.row_plan);
    }
    purify::PurifyOptions purify_options;
    purify_options.enable_denoise = false;
    purify_options.min_deskew_deg = 2.0;
    purify_options.input_max_side_px = 8192;
    purify_options.page_max_side_px = 8192;
    purify_options.detect_systems = true;
    for (const std::filesystem::path& file : files) {
        purify_options.source_ids.push_back(file.filename().string());
    }
    purify::PurifiedSet set;
    for (const std::filesystem::path& file : files) {
        auto decoded = common::decode_image(file);
        REQUIRE(decoded.ok());
        auto appended = purify::purify_append(set, decoded.take(), profile, purify_options);
        REQUIRE(appended.ok());
    }
    skeleton::SkeletonSession session(skeleton_options(plan));
    Fixture fixture;
    // 系统窗口（T3）：按虚拟页取该页全部系统条，作为一页一窗追加（与 CLI 的页闭合口径一致）。
    std::size_t system_begin = 0;
    for (int page = 0; page < expected_pages; ++page) {
        std::size_t system_end = system_begin;
        while (system_end < set.systems.size() && set.systems[system_end].system.page == page) {
            ++system_end;
        }
        REQUIRE(system_end > system_begin);
        REQUIRE(session
                    .append_window(std::span<const purify::PurifiedSystem>(set.systems)
                                       .subspan(system_begin, system_end - system_begin))
                    .ok());
        system_begin = system_end;
        auto window = session.take_window();
        REQUIRE(window.ok());
        REQUIRE(window.value().measures.size() == window.value().images.size());
        fixture.pages.push_back(std::move(window.value()));
    }
    REQUIRE(session.finish().ok());
    fixture.meta = session.result().meta;
    fixture.systems = std::move(set.systems);
    return fixture;
}

skeleton::MeasureCropWindow merge(const Fixture& fixture, std::size_t begin, std::size_t end) {
    skeleton::MeasureCropWindow window;
    for (std::size_t i = begin; i < end; ++i) {
        append(window.measures, fixture.pages[i].measures);
        append(window.images, fixture.pages[i].images);
    }
    return window;
}

std::vector<skeleton::MeasureCropWindow> page_chunks(const Fixture& fixture, std::size_t size) {
    std::vector<skeleton::MeasureCropWindow> windows;
    for (std::size_t begin = 0; begin < fixture.pages.size(); begin += size) {
        windows.push_back(merge(fixture, begin, std::min(begin + size, fixture.pages.size())));
    }
    return windows;
}

// 整页系统组窗口（T3）：按 pages_per_window 个虚拟页把该页全部系统条一起追加（同页系统
// 不拆，T2 页级 flatten/cut 口径）；窗口可跨多页。
std::vector<skeleton::MeasureCropWindow> system_chunks(const Fixture& fixture,
                                                       std::size_t pages_per_window) {
    skeleton::SkeletonSession session(skeleton_options(nullptr));
    std::vector<skeleton::MeasureCropWindow> windows;
    std::size_t system_pos = 0;
    for (std::size_t begin_page = 0; begin_page < fixture.pages.size();
         begin_page += pages_per_window) {
        const std::size_t end_page =
            std::min(begin_page + pages_per_window, fixture.pages.size());
        const std::size_t begin = system_pos;
        while (system_pos < fixture.systems.size() &&
               fixture.systems[system_pos].system.page < static_cast<int>(end_page)) {
            ++system_pos;
        }
        REQUIRE(system_pos > begin);
        REQUIRE(session
                    .append_window(std::span<const purify::PurifiedSystem>(fixture.systems)
                                       .subspan(begin, system_pos - begin))
                    .ok());
        auto window = session.take_window();
        REQUIRE(window.ok());
        REQUIRE(window.value().measures.size() == window.value().images.size());
        windows.push_back(std::move(window.value()));
    }
    REQUIRE(session.finish().ok());
    return windows;
}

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
    crop.tab_lines = {20.0f, 40.0f, 60.0f, 80.0f};
    crop.staff_lines = {10.0f, 30.0f, 50.0f, 70.0f, 90.0f};
    crop.time_beats = 4;
    crop.time_beat_type = 4;
    return crop;
}

} // namespace

TEST_CASE(
    "measure window: P/bass/night_dancer K=1/2 页窗口与整批单窗口一致（multi-rest 在窗口首尾）",
    "[measure][window][fixture]") {
    const Fixture fixture = make_fixture("P/bass/night_dancer", nullptr, 4);
    REQUIRE(fixture.pages.size() == 4);
    // 窗口首/尾正好落在 multi-rest 格：index 1（page 0 首格，展开 5 小节）与 index 81（page 3
    // 末格，展开 2）。
    REQUIRE_FALSE(fixture.pages.front().measures.empty());
    REQUIRE_FALSE(fixture.pages.back().measures.empty());
    CHECK(fixture.pages.front().measures.front().index == 1);
    CHECK(fixture.pages.front().measures.front().multi_rest_count == 5);
    CHECK(fixture.pages.back().measures.back().index == 81);
    CHECK(fixture.pages.back().measures.back().multi_rest_count == 2);
    const skeleton::MeasureCropWindow full_window = merge(fixture, 0, 4);
    const StaffOutput full = read_windows(fixture.meta, std::span(&full_window, 1));
    REQUIRE(full.cells.size() == 81);
    REQUIRE(full.symbols.size() == 81);
    // legacy pair（crop.rows 空）：read_staff_cells 由 meta
    // 合成目标行（每格一行）；读行阶段仍为空。
    REQUIRE(full.rows.size() == 81);
    for (std::size_t i = 0; i < full.rows.size(); ++i) {
        CHECK(full.rows[i].index == full.symbols[i].index);
        CHECK(full.rows[i].symbols.index == full.rows[i].index);
    }
    CHECK(full.read_cells == 76); // 5 个 multi-rest 格（1/10/19/68/81）跳过读图
    CHECK_FALSE(full.cells.front().read_attempted);
    CHECK(full.cells.front().audit_state == measure::CellAuditState::kSkippedMultiRest);
    CHECK(full.symbols.front().index == 1);
    CHECK(full.symbols.front().noteheads.empty());
    CHECK_FALSE(full.cells.back().read_attempted);
    CHECK(full.cells.back().audit_state == measure::CellAuditState::kSkippedMultiRest);
    for (const std::size_t size : {std::size_t{1}, std::size_t{2}}) {
        INFO("K=" << size);
        const std::vector<skeleton::MeasureCropWindow> windows = page_chunks(fixture, size);
        const StaffOutput split = read_windows(fixture.meta, windows);
        check_staff_outputs_equal(full, split);
        CHECK(split.cells.size() == 81);
        CHECK(split.symbols.front().index == 1);
        CHECK(split.cells.front().index() == 1);
        // read_measure_rows：legacy rows 空 → 整批与窗口都为空，不因窗口边界多/少行。
        const RowsOutput full_rows = read_rows(fixture.meta, std::span(&full_window, 1));
        const RowsOutput split_rows = read_rows(fixture.meta, windows);
        CHECK(full_rows.rows.empty());
        CHECK(rows_text(full_rows.rows) == rows_text(split_rows.rows));
        CHECK(failure_text(full_rows.failures) == failure_text(split_rows.failures));
    }
}

TEST_CASE("measure window: P/bass/night_dancer 整页系统组 2/3 页窗口与整批一致",
          "[measure][window][fixture]") {
    const Fixture fixture = make_fixture("P/bass/night_dancer", nullptr, 4);
    REQUIRE(fixture.pages.size() == 4);
    REQUIRE(fixture.systems.size() == 27);
    const skeleton::MeasureCropWindow full_window = merge(fixture, 0, 4);
    const StaffOutput full = read_windows(fixture.meta, std::span(&full_window, 1));
    REQUIRE(full.cells.size() == 81);
    for (const std::size_t pages : {std::size_t{2}, std::size_t{3}}) {
        INFO("pages per window=" << pages);
        const std::vector<skeleton::MeasureCropWindow> windows = system_chunks(fixture, pages);
        const StaffOutput split = read_windows(fixture.meta, windows);
        check_staff_outputs_equal(full, split);
    }
}

TEST_CASE("measure window: P/piano/tempruyuan K=1/2 页窗口一致（多行 owned 行图 + 行休止）",
          "[measure][window][fixture]") {
    const common::RowPlan plan = piano_plan();
    const Fixture fixture = make_fixture("P/piano/tempruyuan", &plan, 5);
    REQUIRE(fixture.pages.size() == 5);
    std::size_t cells = 0;
    for (const skeleton::MeasureCropWindow& page : fixture.pages) {
        for (std::size_t i = 0; i < page.measures.size(); ++i) {
            REQUIRE(page.measures[i].rows.size() == 2);
            REQUIRE(page.images[i].rows.size() == 2); // 行图与 MeasureCrop.rows 同下标
            CHECK_FALSE(page.images[i].rows[0].empty());
            CHECK_FALSE(page.images[i].rows[1].empty());
            ++cells;
        }
    }
    CHECK(cells == 80);
    const skeleton::MeasureCropWindow full_window = merge(fixture, 0, 5);
    const StaffOutput full = read_windows(fixture.meta, std::span(&full_window, 1));
    REQUIRE(full.cells.size() == 80);
    REQUIRE(full.symbols.size() == 80);
    REQUIRE(full.rows.size() == 160); // 每格 2 个 kept staff 行（目标 + 非目标）
    for (const measure::StaffRowSymbols& row : full.rows) {
        CHECK(row.symbols.index == row.index);
    }
    for (const std::size_t size : {std::size_t{1}, std::size_t{2}}) {
        INFO("K=" << size);
        const StaffOutput split = read_windows(fixture.meta, page_chunks(fixture, size));
        check_staff_outputs_equal(full, split);
    }
    // read_measure_rows：行图走 images.rows（多行 owned row image）→ 与整批一致。
    const RowsOutput full_rows = read_rows(fixture.meta, std::span(&full_window, 1));
    REQUIRE(full_rows.rows.size() == 160);
    for (const measure::StaffRowSymbols& row : full_rows.rows) {
        CHECK(row.symbols.index == row.index);
    }
    for (const std::size_t size : {std::size_t{1}, std::size_t{2}}) {
        INFO("K=" << size);
        const RowsOutput split = read_rows(fixture.meta, page_chunks(fixture, size));
        CHECK(rows_text(full_rows.rows) == rows_text(split.rows));
        CHECK(failure_text(full_rows.failures) == failure_text(split.failures));
    }
    // 空行图回退：owned 行图是 purify 切行后的权威像素（与整格现裁不逐字节等价），清空后
    // 仍须走 row.local_box 现裁并保持行数与全局 index 对齐（keep=false/无 owned crop 路径）。
    skeleton::MeasureCropWindow fallback = full_window;
    for (skeleton::MeasureCropImages& images : fallback.images) {
        images.rows.assign(images.rows.size(), common::Image{});
    }
    const RowsOutput fallback_rows = read_rows(fixture.meta, std::span(&fallback, 1));
    REQUIRE(fallback_rows.rows.size() == full_rows.rows.size());
    for (std::size_t i = 0; i < fallback_rows.rows.size(); ++i) {
        CHECK(fallback_rows.rows[i].index == full_rows.rows[i].index);
        CHECK(fallback_rows.rows[i].row_index == full_rows.rows[i].row_index);
        CHECK(fallback_rows.rows[i].target == full_rows.rows[i].target);
    }
}

TEST_CASE("measure window: inputs 长度不匹配报 kMeasureFailed；空 inputs=全部单小节",
          "[measure][window]") {
    skeleton::MeasureCropWindow window;
    window.measures = {make_crop(1), make_crop(2)};
    window.images.resize(2);
    for (skeleton::MeasureCropImages& images : window.images)
        images.image = white_image(160, 120);
    skeleton::ScoreMeta meta;
    meta.string_count = 4;
    const std::vector<measure::MeasureCellInput> short_inputs = {
        {window.measures.front().time_beats, window.measures.front().time_beat_type,
         window.measures.front().multi_rest_count}};
    auto staff = measure::read_staff_cells(meta, window, short_inputs);
    REQUIRE_FALSE(staff.ok());
    CHECK(staff.error().code == common::ErrorCode::kMeasureFailed);
    CHECK(staff.error().message.find("inputs size") != std::string::npos);
    auto cells = measure::read_measure_cells(meta, window, short_inputs, {});
    REQUIRE_FALSE(cells.ok());
    CHECK(cells.error().code == common::ErrorCode::kMeasureFailed);
    CHECK(cells.error().message.find("inputs size") != std::string::npos);
    auto rows = measure::read_measure_rows(meta, window, short_inputs);
    REQUIRE_FALSE(rows.ok());
    CHECK(rows.error().code == common::ErrorCode::kMeasureFailed);
    CHECK(rows.error().message.find("inputs size") != std::string::npos);
    // 空 inputs 合法：等价于全部单小节、time=0。
    auto empty_staff = measure::read_staff_cells(meta, window, {});
    REQUIRE(empty_staff.ok());
    CHECK(empty_staff.value().symbols.size() == 2);
    auto empty_rows = measure::read_measure_rows(meta, window, {});
    REQUIRE(empty_rows.ok());
    auto empty_cells = measure::read_measure_cells(meta, window, {}, {});
    REQUIRE(empty_cells.ok());
    CHECK(empty_cells.value().cells.size() == 2);
}