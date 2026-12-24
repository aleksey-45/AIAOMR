// T15：skeleton 目标选择 + 轨道/staff/移调解析（单元：直接喂 SystemCore/SystemHeader）。
// 覆盖 TAB 最近 bass、无 TAB 唯一/显式、旧单 staff+unknown clef、歧义/非 bass/非最近/多 TAB。
// 轨道/staff 形状与跨 system 一致性在 multi_staff_track_matrix_test.cpp。
#include "catch_amalgamated.hpp"

#include <optional>
#include <string>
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

namespace {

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

bool has_warning(const skeleton::SkeletonResult& result, const char* code) {
    for (const skeleton::SkeletonWarning& warning : result.warnings) {
        if (warning.code == code)
            return true;
    }
    return false;
}

} // namespace

TEST_CASE("T15: 旧单 kept staff + clef unknown 选目标并 warning（有/无 TAB）",
          "[skeleton][target]") {
    for (const bool with_tab : {true, false}) {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core =
            core_of(with_tab ? std::vector<skeleton::SystemRow>{staff_row(), tab_row()}
                             : std::vector<skeleton::SystemRow>{staff_row()});
        const auto assigned = assign(core, {skeleton::Clef::kUnknown}, state, result);
        INFO("with_tab=" << with_tab);
        REQUIRE(assigned.ok());
        CHECK(core.rows[0].target);
        CHECK(core.rows[0].track == "bass");
        CHECK(core.rows[0].staff == 0);
        CHECK(core.rows[0].instrument == common::Instrument::kBass);
        CHECK(core.rows[0].transpose_semitones == -12);
        CHECK(result.meta.target_track == std::optional<std::string>{"bass"});
        CHECK(result.meta.target_staff == 0);
        CHECK(has_warning(result, "target_clef_unknown_legacy"));
        if (with_tab) {
            CHECK_FALSE(core.rows[1].target);
            CHECK(core.rows[1].track == "bass");
            CHECK(core.rows[1].staff == 0);
            CHECK(core.rows[1].instrument == common::Instrument::kBass);
        }
    }
}

TEST_CASE("T15: TAB 目标 = TAB 上方最近 kept staff（bass/省略），其他 staff 独立轨",
          "[skeleton][target]") {
    detail::TargetState state;
    skeleton::SkeletonResult result;
    detail::SystemCore core = core_of(
        {staff_row(common::Instrument::kVocal), staff_row(common::Instrument::kBass), tab_row()});
    const auto assigned =
        assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result);
    REQUIRE(assigned.ok());
    CHECK_FALSE(core.rows[0].target);
    CHECK(core.rows[0].track == "vocal");
    CHECK(core.rows[0].instrument == common::Instrument::kVocal);
    CHECK(core.rows[0].transpose_semitones == 0);
    CHECK(core.rows[1].target);
    CHECK(core.rows[1].track == "bass");
    CHECK(core.rows[1].staff == 0);
    CHECK(core.rows[1].transpose_semitones == -12);
    CHECK(core.rows[2].track == "bass");
    CHECK(core.rows[2].staff == 0);
    CHECK(core.rows[2].instrument == common::Instrument::kBass);
    CHECK_FALSE(core.rows[2].target);
    CHECK(result.meta.target_track == std::optional<std::string>{"bass"});
    CHECK(result.meta.target_staff == 0);
    CHECK_FALSE(has_warning(result, "target_clef_unknown_legacy"));
}

TEST_CASE("T15: TAB/显式目标的冲突硬错误", "[skeleton][target]") {
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kBass, nullptr, true),
                                           staff_row(common::Instrument::kVocal), tab_row()});
        expect_error(assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result),
                     "target_not_nearest");
    }
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kVocal), tab_row()});
        expect_error(assign(core, {skeleton::Clef::kBass}, state, result), "target_not_bass");
    }
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core =
            core_of({staff_row(common::Instrument::kBass), tab_row(), tab_row()});
        expect_error(assign(core, {skeleton::Clef::kBass}, state, result), "multiple_tab_rows");
    }
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kBass, nullptr, true),
                                           staff_row(common::Instrument::kBass, nullptr, true)});
        expect_error(assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result),
                     "target_ambiguous");
    }
}

TEST_CASE("T15: 无 TAB 目标规则（唯一 bass / 显式 * / 歧义 / 无 bass）", "[skeleton][target]") {
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core =
            core_of({staff_row(common::Instrument::kBass), staff_row(common::Instrument::kVocal)});
        REQUIRE(assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result).ok());
        CHECK(core.rows[0].target);
        CHECK(core.rows[0].track == "bass");
        CHECK_FALSE(core.rows[1].target);
        CHECK(core.rows[1].track == "vocal");
    }
    {
        // 两个 bass 候选：显式 * 选定，另一 bass 用显式 @track 分轨。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kBass, "low"),
                                           staff_row(common::Instrument::kBass, "high", true)});
        REQUIRE(assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result).ok());
        CHECK_FALSE(core.rows[0].target);
        CHECK(core.rows[0].track == "low");
        CHECK(core.rows[1].target);
        CHECK(core.rows[1].track == "high");
        CHECK(result.meta.target_track == std::optional<std::string>{"high"});
        CHECK(result.meta.target_staff == 0);
    }
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kBass),
                                           staff_row(common::Instrument::kBass), tab_row()});
        core.rows.pop_back(); // 无 TAB 的两个隐式 bass 候选 → 歧义
        expect_error(assign(core, {skeleton::Clef::kBass, skeleton::Clef::kBass}, state, result),
                     "target_ambiguous");
    }
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kVocal)});
        REQUIRE(assign(core, {skeleton::Clef::kBass}, state, result).ok());
        CHECK(core.rows[0].target);
        CHECK(core.rows[0].track == "vocal");
        CHECK(core.rows[0].transpose_semitones == 0);
    }
    {
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kVocal, nullptr, true)});
        REQUIRE(assign(core, {skeleton::Clef::kBass}, state, result).ok());
        CHECK(core.rows[0].target);
        CHECK(core.rows[0].track == "vocal");
        CHECK(core.rows[0].transpose_semitones == 0);
    }
    {
        // 多 kept staff 且 clef unknown：不享受 legacy 例外。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core =
            core_of({staff_row(common::Instrument::kBass), staff_row(common::Instrument::kVocal)});
        expect_error(assign(core, {skeleton::Clef::kUnknown, skeleton::Clef::kBass}, state, result),
                     "target_unknown");
    }
    {
        // 无 TAB 的单谱表小提琴页：不需要 TAB/弦数，唯一 pitched staff 可作为目标。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kViolin)});
        REQUIRE(assign(core, {skeleton::Clef::kTreble}, state, result).ok());
        CHECK(core.rows[0].target);
        CHECK(core.rows[0].track == "violin");
        CHECK(core.rows[0].instrument == common::Instrument::kViolin);
        CHECK(core.rows[0].transpose_semitones == 0);
        CHECK(result.meta.target_track == std::optional<std::string>{"violin"});
        CHECK_FALSE(has_warning(result, "target_clef_unknown_legacy"));
    }
    {
        // 无 TAB 单谱表 guitar：fretted，目标缺省标准调弦，不需要 TAB 行。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kGuitar)});
        REQUIRE(assign(core, {skeleton::Clef::kTreble}, state, result).ok());
        CHECK(core.rows[0].target);
        CHECK(core.rows[0].instrument == common::Instrument::kGuitar);
        CHECK(core.rows[0].transpose_semitones == -12);
    }
    {
        // 无 TAB 多 fretted（guitar+bass）：隐式目标仍优先 bass（旧缺省不被 guitar 抢）。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core =
            core_of({staff_row(common::Instrument::kGuitar), staff_row(common::Instrument::kBass)});
        REQUIRE(assign(core, {skeleton::Clef::kTreble, skeleton::Clef::kBass}, state, result).ok());
        CHECK_FALSE(core.rows[0].target);
        CHECK(core.rows[1].target);
        CHECK(core.rows[1].instrument == common::Instrument::kBass);
        CHECK(core.rows[1].track == "bass");
    }
    {
        // TAB 上方是 vocal：TAB 目标仍必须 guitar/bass/omitted。
        detail::TargetState state;
        skeleton::SkeletonResult result;
        detail::SystemCore core = core_of({staff_row(common::Instrument::kViolin), tab_row()});
        expect_error(assign(core, {skeleton::Clef::kTreble}, state, result), "target_not_bass");
    }
}
