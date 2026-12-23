#pragma once

// assemble/layout：从 staff 符号（符头/符干/梁/符尾/附点/连音）与休止推导真实时值，
// 再把 TAB 列按 x 对齐到节奏事件上。只在 assemble/layout/ 内使用。

#include <map>
#include <string>
#include <vector>

#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/assemble/api.hpp"
#include "tracks/model.hpp"

namespace aiaomr::assemble::detail {

struct RhythmBuild {
    // key = 显示格 index；value = 该格的小节内 beats（多小节休止只放整小节休止）。
    std::map<int, std::vector<Beat>> beats_by_display;
    // key = 显示格 index；value = 该格的连音段（下标是 beats_by_display 对应小节的 beat 下标）。
    std::map<int, std::vector<SlurSpan>> slurs_by_display;
    std::vector<std::string> warnings;
    std::vector<LossyReason> lossy_reasons;
    // 逐小节对齐诊断（TAB 列 → staff 事件 / 补写 / 丢弃）。
    std::vector<MeasureAlignment> alignment;
};

// T18B-Consumer：单个非目标 staff 行的 staff-only 节奏（无 TAB 列；written pitch 由谱面音高得到）。
struct RowPitchContext {
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    int key_fifths{0};
};

struct RowRhythm {
    std::map<int, std::vector<Beat>> beats_by_display;
    std::map<int, std::vector<SlurSpan>> slurs_by_display;
};

// 时值优先 staff（符头/符干/梁/符尾/附点/休止），判不出时按四分音符兜底并记 lossy；
// 音高优先 TAB 数字，TAB 没有该列时用 staff 符头音高（谱号/调号/临时记号）+ 调弦换算弦品。
// 只有一侧有证据也照写：staff 仅有时值→补音高；TAB 仅有数字→补默认时值。
// cells_by_index 是显示格 index→MeasureCell 的单一表（assemble 构造，重复 index 已取第一份）。
RhythmBuild build_rhythm(const skeleton::SkeletonResult& skeleton,
                         const std::map<int, const measure::MeasureCell*>& cells_by_index,
                         const std::vector<measure::StaffSymbols>& staff_symbols,
                         const ScoreHeader& header, const TargetStaffMeta& target_meta);

// 逐行输入：rows_by_cell 为某 (track,staff) 在各显示格的 StaffRowSymbols；rows 缺失的格清空 tie
// 链（轨道缺席）。rests 用 crop.image 帧；written pitch 由 pitch_by_display（per-row effective
// clef/key）经 staff_pitch 得到；不读 TAB、不合并、不产 target 投影；诊断由调用方决定是否采用。
RowRhythm build_staff_row_rhythm(const skeleton::SkeletonResult& skeleton,
                                 const std::map<int, const measure::StaffRowSymbols*>& rows_by_cell,
                                 const std::map<int, const measure::MeasureData*>& data_by_index,
                                 const std::map<int, RowPitchContext>& pitch_by_display);

} // namespace aiaomr::assemble::detail
