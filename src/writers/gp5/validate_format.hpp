#pragma once

// writers/gp5 内部：GP5 可表示范围校验（模型不变量由 assemble::validate_score 负责）。
// 只在 writers/gp5 与 writers/api.cpp 内使用。

#include <span>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"

namespace aiaomr::writers::detail {

// 返回 GP5 可表示范围之外的错误；空 = 可编码。文案与原 validate 保持一致。
std::vector<std::string> validate_gp5_format(const assemble::ScoreDocument& document);

// canonical track 容器：按写出轨选择校验（write_tracks 空 = 默认 target 轨；显式列表
// 去重保序）。追加 tempo/repeat、写出轨数上限、逐轨 string_count/tuning/fret/clef/program、
// 多谱表拒绝；模型错误（未知 TrackId/target 缺失/多 staff 等）由 assemble::validate_score 报。
std::vector<std::string> validate_gp5_format(const assemble::ScoreDocument& document,
                                             std::span<const common::TrackId> write_tracks);

} // namespace aiaomr::writers::detail
