#pragma once

// writers 内部：写出轨选择与 GM program 解析（GP7/MusicXML 共用）。

#include <optional>
#include <span>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"

namespace aiaomr::writers::detail {

// 解析写出轨：旧单轨文档（tracks 为空）返回空列表；canonical 选择为空 = target 轨；
// 显式列表按顺序去重（调用方已去重时等价）。未知 TrackId / 缺 target 返回 E_WRITE。
common::Result<std::vector<const assemble::Track*>>
resolve_write_tracks(const assemble::ScoreDocument& document,
                     std::span<const common::TrackId> write_tracks);

// 每轨的 GM program：显式 program 优先；否则按 instrument 默认（表内缺省见 track_select.cpp）。
// 返回 nullopt = 该乐器没有可用的缺省 program（unknown/drums；assemble validate 已拒绝）。
std::optional<int> resolve_program(const assemble::TrackHeader& header);

} // namespace aiaomr::writers::detail
