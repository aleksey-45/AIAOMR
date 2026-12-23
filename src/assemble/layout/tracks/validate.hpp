#pragma once

// assemble/layout 内部：canonical track/staff/pitch 模型校验（validate_score 的 tracks 非空路径）。

#include <span>
#include <vector>

#include "aiaomr/assemble/api.hpp"

namespace aiaomr::assemble::detail {

// errors 检查全部 track/staff 结构与内容不变量；warnings/lossy/incomplete_beats 汇总
// write_tracks 选择的 track（空 = 默认 target 轨的 target staff）。
ScoreValidation validate_track_document(const ScoreDocument& document,
                                        std::span<const common::TrackId> write_tracks);

} // namespace aiaomr::assemble::detail
