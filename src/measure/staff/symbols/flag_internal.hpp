#pragma once

// flag_scan / flag_bays 共享的 deg 归一小工具与钩间白区计数声明（层内头，不跨层暴露）。
// 符尾接受阈值统一来自 StaffSymbolOptions::Flags（deg/deg²/比例/count），不写死像素：
// 同一形状在 P（deg 24-31）与 V（deg 17-21）下含义一致；光栅 floor 只作机械下限。

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

inline int deg_px(double ratio, double deg, int floor_px) {
    return std::max(floor_px, static_cast<int>(std::lround(ratio * deg)));
}

inline int deg_area(double ratio, double deg, int floor_px) {
    return std::max(floor_px, static_cast<int>(std::lround(ratio * deg * deg)));
}

// 墨迹点的四舍五入整数 bbox（含端点）；空输入返回空 Rect。
inline common::Rect point_bounds(const std::vector<common::PointF>& points) {
    if (points.empty()) {
        return {};
    }
    int min_x = std::numeric_limits<int>::max();
    int max_x = std::numeric_limits<int>::min();
    int min_y = std::numeric_limits<int>::max();
    int max_y = std::numeric_limits<int>::min();
    for (const common::PointF& point : points) {
        const int x = static_cast<int>(std::lround(point.x));
        const int y = static_cast<int>(std::lround(point.y));
        min_x = std::min(min_x, x);
        max_x = std::max(max_x, x);
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    }
    return common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};
}

struct BayResult {
    int count{0};
};

// 符尾钩间白区计数：白区被细笔画围成封闭洞或右侧开口湾时算一个钩；最多计 2。
BayResult count_flag_bays(const std::vector<common::PointF>& ink, double deg,
                          const StaffSymbolOptions::Flags& options);

} // namespace aiaomr::measure::detail::staff
