// T15：轨道/staff 解析矩阵（keys/piano 同轨、组错硬错误、跨 system 目标轨与 staff 形状一致）。
#include "catch_amalgamated.hpp"

#include <optional>
#include <string>
#include <cstdint>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "../../api/internal.hpp"
#include "../../internal/header.hpp"
#include "../../internal/system_detect.hpp"

namespace common = aiaomr::common;
namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace purify = aiaomr::purify;

namespace {

bool same_rect(const common::Rect& a, const common::Rect& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

skeleton::SystemRow staff_row(common::Instrument instrument = common::Instrument::kUnknown,
                              const char* track = nullptr, bool explicit_target = false) {
    skeleton::SystemRow row;
    row.kind = common::RowKind::kStaff;
    row.instrument = instrument;
    if (track != nullptr)
        row.track = track;
    row.target = explicit_target;
    return row;
}

skeleton::SystemRow tab_row() {
    skeleton::SystemRow row;
    row.kind = common::RowKind::kTab;
    return row;
}

detail::SystemHeader header_for(const detail::SystemCore& core,
                                const std::vector<skeleton::Clef>& staff_clefs) {
    detail::SystemHeader header;
    std::size_t next = 0;
    for (std::size_t index = 0; index < core.rows.size(); ++index) {
        if (core.rows[index].kind != common::RowKind::kStaff)
            continue;
        detail::RowHeader row;
        row.kind = common::RowKind::kStaff;
        row.row_index = static_cast<int>(index);
        row.clef = next < staff_clefs.size() ? staff_clefs[next] : skeleton::Clef::kUnknown;
        ++next;
        header.rows.push_back(row);
    }
    return header;
}

common::Result<void> assign(detail::SystemCore& core,
                            const std::vector<skeleton::Clef>& staff_clefs,
                            detail::TargetState& state, skeleton::SkeletonResult& result,
                            int system_index = 1) {
    const detail::SystemHeader header = header_for(core, staff_clefs);
    return detail::assign_system_tracks(core, header, state, result, system_index, 0);
}

detail::SystemCore core_of(std::vector<skeleton::SystemRow> rows) {
    detail::SystemCore core;
    core.rows = std::move(rows);
    return core;
}

void expect_error(const common::Result<void>& result, const char* code) {
    REQUIRE_FALSE(result.ok());
    CHECK(result.error().code == common::ErrorCode::kSkeletonFailed);
    CHECK(result.error().message.find(code) != std::string::npos);
}

} // namespace

TEST_CASE("T15: keys/piano 相邻两行同 track staff 0/1；非目标/组错硬错误", "[skeleton][target]") {
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core =
            core_of({staff_row(common::Instrument::kKeys), staff_row(common::Instrument::kKeys),
                     staff_row(common::Instrument::kBass), tab_row()});
        const auto assigned = assign(
            core, {skeleton::Clef::kUnknown, skeleton::Clef::kUnknown, skeleton::Clef::kBass},
            state, result);
        REQUIRE(assigned.ok());
        CHECK(core.rows[2].target);
        CHECK(core.rows[0].track == "keys");
        CHECK(core.rows[0].staff == 0);
        CHECK(core.rows[1].track == "keys");
        CHECK(core.rows[1].staff == 1);
        CHECK(core.rows[1].transpose_semitones == 0);
        CHECK(core.rows[2].track == "bass");
        CHECK(core.rows[2].staff == 0);
        CHECK(result.meta.target_staff == 0);
    }
    {
        // 非目标 kept staff 省略 instrument → 轨道解析失败（不猜）。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core =
            core_of({staff_row(common::Instrument::kBass, nullptr, true), staff_row()});
        expect_error(assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result),
                     "track_layout_invalid");
    }
    {
        // sax 泛称无隐式移调（CLI/RowSpec API 未给显式量）→ 轨道解析失败。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kBass, nullptr, true),
                                           staff_row(common::Instrument::kSax)});
        expect_error(assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result),
                     "track_layout_invalid");
    }
    {
        // 两个隐式 bass 同乐器多行（无显式 @track）→ 轨道歧义失败。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kBass, nullptr, true),
                                           staff_row(common::Instrument::kBass)});
        expect_error(assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result),
                     "track_layout_invalid");
    }
}

TEST_CASE("T15: 跨 system 目标轨/staff 一致与轨道 staff 形状一致", "[skeleton][target]") {
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore first = core_of({staff_row(common::Instrument::kBass, "bass", true)});
        REQUIRE(assign(first, {skeleton::Clef::kBass}, state, result, 1).ok());
        detail::SystemCore second = core_of({staff_row(common::Instrument::kBass, "other", true)});
        expect_error(assign(second, {skeleton::Clef::kBass}, state, result, 2),
                     "target_track_conflict");
    }
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore first =
            core_of({staff_row(common::Instrument::kKeys), staff_row(common::Instrument::kKeys),
                     staff_row(common::Instrument::kBass, "bass", true), tab_row()});
        REQUIRE(assign(first,
                       {skeleton::Clef::kUnknown, skeleton::Clef::kUnknown, skeleton::Clef::kBass},
                       state, result, 1)
                    .ok());
        // 同 keys track 在 system 2 只剩 1 个 staff → 形状不一致（不允许部分缺席/重编号）。
        detail::SystemCore second =
            core_of({staff_row(common::Instrument::kKeys),
                     staff_row(common::Instrument::kBass, "bass", true), tab_row()});
        expect_error(
            assign(second, {skeleton::Clef::kUnknown, skeleton::Clef::kBass}, state, result, 2),
            "track_staff_layout_mismatch");
    }
    {
        // 整轨缺席允许；再次出现时形状须一致。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore first =
            core_of({staff_row(common::Instrument::kKeys), staff_row(common::Instrument::kKeys),
                     staff_row(common::Instrument::kBass, "bass", true), tab_row()});
        REQUIRE(assign(first,
                       {skeleton::Clef::kUnknown, skeleton::Clef::kUnknown, skeleton::Clef::kBass},
                       state, result, 1)
                    .ok());
        detail::SystemCore second =
            core_of({staff_row(common::Instrument::kBass, "bass", true), tab_row()});
        REQUIRE(assign(second, {skeleton::Clef::kBass}, state, result, 2).ok());
        detail::SystemCore third =
            core_of({staff_row(common::Instrument::kKeys), staff_row(common::Instrument::kKeys),
                     staff_row(common::Instrument::kBass, "bass", true), tab_row()});
        REQUIRE(assign(third,
                       {skeleton::Clef::kUnknown, skeleton::Clef::kUnknown, skeleton::Clef::kBass},
                       state, result, 3)
                    .ok());
        CHECK(result.meta.target_track == std::optional<std::string>{"bass"});
        CHECK(result.meta.target_staff == 0);
    }
}

TEST_CASE("T15: 多行含 kNumber 占位（无 crop）不参与几何切分/不崩", "[skeleton][target]") {
    detail::SystemCore system;
    skeleton::SystemRow staff_a;
    staff_a.kind = common::RowKind::kStaff;
    staff_a.lines = {20.0f, 30.0f, 40.0f, 50.0f, 60.0f};
    staff_a.target = true;
    skeleton::SystemRow number;
    number.kind = common::RowKind::kNumber;
    skeleton::SystemRow staff_b;
    staff_b.kind = common::RowKind::kStaff;
    staff_b.lines = {100.0f, 110.0f, 120.0f, 130.0f, 140.0f};
    skeleton::SystemRow tab;
    tab.kind = common::RowKind::kTab;
    tab.lines = {170.0f, 180.0f, 190.0f, 200.0f};
    system.rows = {staff_a, number, staff_b, tab};
    system.staff_lines = staff_a.lines;
    system.tab_lines = tab.lines;

    const detail::Gray gray{240, 240, std::vector<uint8_t>(240 * 240, 255)};
    common::Image page_image;
    page_image.width = 240;
    page_image.height = 240;
    page_image.channels = 1;
    page_image.pixels.assign(240 * 240, 255);
    const detail::StructureMarks marks;
    const detail::PrintedChain printed;
    const std::vector<common::Rect> boxes{common::Rect{0, 0, 240, 240}};
    const detail::HeaderCut header_cut;
    const skeleton::SkeletonThresholds thresholds;
    const std::vector<int> signature_row_cut{0, 0, 0, 0};

    const auto make_crop = [](int y, int height, std::vector<float> lines, uint8_t value) {
        purify::RowCrop crop;
        crop.box = common::Rect{0, y, 240, height};
        crop.image.width = 240;
        crop.image.height = height;
        crop.image.channels = 1;
        crop.image.pixels.assign(static_cast<std::size_t>(240) * height, value);
        crop.lines = std::move(lines);
        return crop;
    };
    std::vector<purify::RowCrop> row_crops(4);
    row_crops[0] = make_crop(10, 70, {10.0f, 20.0f, 30.0f, 40.0f, 50.0f}, 200);
    row_crops[2] = make_crop(88, 82, {12.0f, 22.0f, 32.0f, 42.0f, 52.0f}, 201);
    row_crops[3] = make_crop(168, 42, {2.0f, 12.0f, 22.0f, 32.0f}, 202);
    {
        const detail::CellContext ctx{gray,       page_image, system,  marks,     printed, boxes,
                                      header_cut, thresholds, 128.0,   0,         1,       0,
                                      240,        false,      nullptr, &row_crops};
        skeleton::SkeletonResult result;
        skeleton::MeasureCrop measure;
        skeleton::MeasureCropImages images;
        detail::fill_measure_rows(ctx, signature_row_cut, boxes.front(), 1, result, measure,
                                  images);
        REQUIRE(measure.rows.size() == 4);
        REQUIRE(images.rows.size() == measure.rows.size());
        CHECK(images.rows[0].width == 240);
        CHECK(images.rows[0].height == 70);
        CHECK(same_rect(measure.rows[0].box, common::Rect{0, 10, 240, 70}));
        CHECK(images.rows[0].pixels.front() == 200);
        CHECK(measure.rows[1].kind == common::RowKind::kNumber);
        CHECK(images.rows[1].empty());
        CHECK(measure.rows[1].lines.empty());
        CHECK(measure.rows[1].local_box.empty());
        CHECK(images.rows[2].height == 82);
        CHECK(images.rows[3].height == 42);
        CHECK(images.staff_image.width == 240);
        CHECK(images.staff_image.height == 70);
        CHECK(images.tab_image.height == 42);
        CHECK(same_rect(measure.staff_local_box, common::Rect{0, 10, 240, 70}));
        CHECK(same_rect(measure.tab_local_box, common::Rect{0, 168, 240, 42}));
    }
    {
        // 无 crop（旧路径/恢复行）：几何空白切分只看 staff/TAB；kNumber 零高占位不取 lines。
        const detail::CellContext ctx{gray,       page_image, system,  marks,  printed, boxes,
                                      header_cut, thresholds, 128.0,   0,      1,       0,
                                      240,        false,      nullptr, nullptr};
        skeleton::SkeletonResult result;
        skeleton::MeasureCrop measure;
        skeleton::MeasureCropImages images;
        detail::fill_measure_rows(ctx, signature_row_cut, boxes.front(), 1, result, measure,
                                  images);
        REQUIRE(measure.rows.size() == 4);
        REQUIRE(images.rows.size() == measure.rows.size());
        CHECK(measure.rows[1].kind == common::RowKind::kNumber);
        CHECK(images.rows[1].empty());
        CHECK(measure.rows[1].lines.empty());
        CHECK(measure.rows[1].local_box.empty());
        CHECK(measure.rows[0].local_box.height > 0);
        CHECK(measure.rows[2].local_box.height > 0);
        CHECK(measure.rows[3].local_box.height > 0);
    }
}
