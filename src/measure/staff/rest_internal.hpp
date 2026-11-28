#pragma once

// measure/staff 内部共享：候选块、结构签名与分类辅助。只允许 src/measure/staff/ 内 include。

#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::rest {

struct Component {
    common::Rect box;
    std::vector<uint8_t> mask;  // bbox-local, 1 = ink（已忽略谱线行）
    int ink{0};
};

struct Features {
    common::Rect box;
    double width_deg{0};
    double height_deg{0};
    double area_deg2{0};
    double fill{0};
    double aspect{0};
    int hooks{0};
    std::vector<common::Rect> hook_boxes;
    int top_line{-1};
    int bottom_line{-1};
    int line_index{-1};
    double edge_top_deg{0};
    double edge_bottom_deg{0};
    double ink_below_top{0};
    double ink_above_bottom{0};
    enum class Anchor { kNone, kHang, kSit } anchor{Anchor::kNone};
};

// 二值化 + 谱线忽略 + 连通域 + 碎片合并；返回裁片坐标的候选块。
std::vector<Component> find_components(const common::Image& image,
                                       const std::vector<float>& lines, double deg,
                                       const RestThresholds& thresholds);

// 线位 + 结构签名；不判类型。
Features extract_features(const Component& component, const std::vector<float>& lines,
                          double deg);

int kind_index(RestKind kind);
std::string kind_name(RestKind kind);

}  // namespace aiaomr::measure::detail::rest
