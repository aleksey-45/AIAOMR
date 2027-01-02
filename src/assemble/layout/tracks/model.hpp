#pragma once

// assemble/layout 内部（T18B）：目标 staff 元数据解析 + canonical track 容器装配。

#include <map>
#include <optional>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::assemble::detail {

// 目标轨/staff 的写谱元数据：
// - legacy_curves=true（旧单 staff+TAB / 合成旧文档，crop.rows 全空）：沿用旧
//   ScoreMeta.clef/key/key_changes/clef_changes 按 display index 传播（目标即首行）；
// - legacy_curves=false（多行路径）：T23 生效值（crop.rows 目标行）逐显示格；clef/key 的
//   unknown 是真值（key_explicit=false 时 key 为空），绝不读全局 meta.clef/key。
struct TargetStaffCell {
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    std::optional<KeySignature> key;
};

struct TargetStaffMeta {
    bool legacy_curves{true};
    common::TrackId track{"bass"};
    int staff{0};
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    int key_fifths{0};
    int transpose_semitones{-12};
    std::map<int, TargetStaffCell> effective; // 显示格 index → 生效 clef/key（多行）
};

TargetStaffMeta resolve_target_meta(const skeleton::SkeletonResult& skeleton);

// 在原有目标投影（document.header/measures）完成后运行：给 target 投影 Note 补
// staff/tab/written_pitch；由 T15 的 meta.systems[].rows（无则旧单轨兜底）构建全部
// Track/Staff/TrackMeasure；目标轨内容 = 投影的 target staff；非目标轨 present 时空
// beats/staves（T17 填内容）；缺席轨 present=false + 空 staves。可能返回 E_WRITE（目标缺席/
// 移调未解析/轨道 staff 布局不一致）。
common::Result<void> build_canonical_tracks(const skeleton::SkeletonResult& skeleton,
                                            ScoreDocument& document,
                                            const TargetStaffMeta& target_meta);

// 对非目标 kept staff 行（target=false；含 target 轨的额外 staff）：
// - per-row clef/key 传播（explicit/known 才更新，否则继承；不读 global meta）→ 更新 Staff
//   初始/变化与 StaffMeasure effective clef/key；
// - 用 row.symbols（row-local）+ row.rests（crop.image 帧）经 staff-only rhythm（无 TAB）生成
//   beats/slurs/pitch；written pitch = 谱面 pitch，不写 tab/string/fret；tie/slide 按写谱音高；
// - target row 仍以 T16/T18B 目标链为准；缺席行/无行清 tie 链、保留 present 占位。
// 不把非目标行诊断并入 LayoutResult（保持 target-only warnings/lossy 不变）；多轨 lossy 由
// T19D/selected validate 处理。
common::Result<void>
apply_staff_rows(const skeleton::SkeletonResult& skeleton,
                 const std::vector<measure::StaffRowSymbols>& staff_rows,
                 const std::map<int, const measure::MeasureData*>& data_by_index,
                 ScoreDocument& document);

} // namespace aiaomr::assemble::detail
