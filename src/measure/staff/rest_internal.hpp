#pragma once

// measure 层内部共享：休止候选块与结构签名；staff.rest 内部共用。

#include <cmath>
#include <cstddef>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure::detail::rest {

struct Component {
    common::Rect box;
    std::vector<uint8_t> mask; // bbox-local, 1 = ink（已忽略谱线行）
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
    int top_line{-1};
    int bottom_line{-1};
    int line_index{-1};
    enum class Anchor { kNone, kHang, kSit } anchor{Anchor::kNone};
};

// 线位最近索引（候选结构签名与模板结果共用同一口径）。
inline int nearest_line_index(double y, const std::vector<float>& lines) {
    int best = -1;
    double best_distance = 1e9;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const double distance = std::abs(y - static_cast<double>(lines[i]));
        if (distance < best_distance) {
            best_distance = distance;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// 在已灰度化的裁片上做带内 Otsu 二值化 + 谱线忽略 + 连通域 + 碎片合并；返回裁片坐标候选块。
std::vector<Component> find_components(const cv::Mat& gray, const std::vector<float>& lines,
                                       double deg, const RestThresholds& thresholds);

// 线位 + 结构签名；不判类型。
Features extract_features(const Component& component, const std::vector<float>& lines, double deg);

// ---- 模板路径（rest_template.cpp；trace 只观测） ----
// symbols 只用于屏蔽 notehead/stem/beam；flags 不屏蔽。trace 非空时收集模板 gate 评估。
struct TemplatedRest {
    StaffRest rest;
    std::vector<int> trace_indexes; // 归属该休止的 trace 下标（合并后回填 accepted）
};
std::vector<TemplatedRest> match_rest_templates(const skeleton::MeasureInput& crop,
                                                const StaffSymbols* symbols,
                                                const cv::Mat& ink_rich,
                                                std::vector<DecisionTrace>* trace);

// 把模板找到的四/八/十六/三十二分并入 rests：合并 guard 由 rest_decision 判定，
// 这里只按 Decision 删除/追加；全/二结构法结果保持原样。
void merge_template_rests(std::vector<StaffRest>& rests, const skeleton::MeasureInput& crop,
                          const StaffSymbols* symbols, const cv::Mat& ink_rich,
                          std::vector<DecisionTrace>* trace);

// 附点休止：只在已检出休止字形的右侧找小圆点；不整格扫描。
void detect_rest_dots(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
                      std::vector<StaffRest>& rests);

} // namespace aiaomr::measure::detail::rest
