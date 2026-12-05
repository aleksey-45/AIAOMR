#pragma once

// flag_scan / flag_bays 共享的 deg 归一常量与钩间白区计数声明（层内头，不跨层暴露）。
// 符尾判据里的“大小”一律按 deg 归一，不写死像素：同一形状在 P（deg 24-31）与 V（deg 17-21）
// 下含义必须一致。注释里的像素是 deg=17 时的等效值（旧代码写死的就是这些值）。

#include <algorithm>
#include <cmath>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::measure::detail::staff {

constexpr double kMinInkAreaDeg2 = 0.042;        // 12px
constexpr double kMinGroupAreaDeg2 = 0.028;      // 8px
constexpr double kMinBoxDeg = 0.24;              // 4px
constexpr double kBayMaxThicknessDeg = 0.18;     // 3px
constexpr double kMinBarrierThicknessDeg = 0.06; // 1px

inline int deg_px(double ratio, double deg, int floor_px) {
    return std::max(floor_px, static_cast<int>(std::lround(ratio * deg)));
}

inline int deg_area(double ratio, double deg, int floor_px) {
    return std::max(floor_px, static_cast<int>(std::lround(ratio * deg * deg)));
}

struct BayResult {
    int count{0};
};

// 符尾钩间白区计数：白区被细笔画围成封闭洞或右侧开口湾时算一个钩；最多计 2。
BayResult count_flag_bays(const std::vector<common::PointF>& ink, double deg);

} // namespace aiaomr::measure::detail::staff