#pragma once

// assemble/layout 内部：canonical track/staff/pitch 模型校验（validate_score 的 tracks 非空路径）。

#include <span>
#include <vector>

#include "aiaomr/assemble/api.hpp"

namespace aiaomr::assemble::detail {

// 跨小节校验计数：legacy 与 canonical 两条校验路径共用 lossy 原因聚合。
struct ValidationLossyCounts {
    int empty_measures{0};
    int duration_mismatch_measures{0};
    int duration_gap_measures{0};
    int duration_overflow_measures{0};
    int incomplete_beats{0};
};

// 结构化 lossy 原因（按 code 聚合）；顺序固定，结果可复现。
void append_lossy_reasons(const ValidationLossyCounts& counts,
                          std::vector<LossyReason>& lossy_reasons);

// 校验 system_break_after：升序显示小节号、落在完整显示格末尾、不能断在末 system。
void validate_system_breaks(const ScoreDocument& document, std::vector<std::string>& errors);

// errors 检查全部 track/staff 结构与内容不变量；warnings/lossy/incomplete_beats 汇总
// write_tracks 选择的 track（空 = 默认 target 轨的 target staff）。
ScoreValidation validate_track_document(const ScoreDocument& document,
                                        std::span<const common::TrackId> write_tracks);

} // namespace aiaomr::assemble::detail
