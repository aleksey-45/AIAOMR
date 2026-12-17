#pragma once

// purify 层内共享常量与 warning 辅助；不进入 public API。
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/purify/api.hpp"

namespace aiaomr::purify::detail {

// 倾斜搜索范围必须大于 max_deskew_deg，否则无法判定“超过上限不转”。
inline constexpr double kSkewSearchDeg = 15.0;
// 倾斜回退的多阈值估计梯度（由高到低：先取墨迹更全的）。P 的 5 线组几何回退与 V 的
// 系统带拼接失败回退复用同一组；只约束回退候选，不改正常页的常规 deskew 门。
inline constexpr int kFallbackSkewThresholds[] = {215, 205, 190, 170, 150};
// S 切段重叠：落在 [min_overlap, 0.40] 内，保证拼接搜索能覆盖。
inline constexpr double kScrollSplitOverlap = 0.20;
// 输出页最短边下限；极小页面直接按整页处理。
inline constexpr int kMinPageSidePx = 8;

inline void add_warning(std::vector<PurifyWarning>& warnings, std::string code,
                        std::string message,
                        std::optional<common::Rect> where = std::nullopt) {
    PurifyWarning warning;
    warning.code = std::move(code);
    warning.message = std::move(message);
    warning.where = where;
    warnings.push_back(std::move(warning));
}

inline double effective_max_ui_cover(double max_ui_cover) {
    if (!(max_ui_cover > 0.0)) {
        return 0.40;
    }
    return std::clamp(max_ui_cover, 0.0, 1.0);
}

inline void append_warnings(std::vector<PurifyWarning>& target,
                            const std::vector<PurifyWarning>& source) {
    target.insert(target.end(), source.begin(), source.end());
}

}  // namespace aiaomr::purify::detail
