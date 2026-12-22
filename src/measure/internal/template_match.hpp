#pragma once

#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

// 模板匹配内核（休止/临时记号共用）：模板位图重采样、1px 容差评分、锚点行扫描 + NMS。
// 实现在 staff/rest/rest_template_match.cpp（保留原路径以稳定 C4 registry 的源码行引用，
// 模块归属按 shared 检查，见 docs/architecture/module_contracts.md §3.1）。

namespace aiaomr::measure::detail::templ {

struct TemplateScore {
    int x{0};
    int y{0};
    int w{0};
    int h{0};
    double coverage{0.0};
    double precision{0.0};
    double score{0.0};
};

// 形状门（coverage / precision / score，均 0..1）：proposal/verify 的阈值由调用方
// （staff.rest）按 BLSME 原型分布给出；内核只做比较。
struct ShapeGate {
    double min_coverage{1.0};
    double min_precision{1.0};
    double min_score{1.0};
};

// 把 deg=17 基准模板按目标宽度/高度最近邻缩放。
std::vector<std::vector<uint8_t>> resample_template(const char* const* rows, int base_w, int base_h,
                                                    int width, int height);

// 在 (x,y) 处对二值目标评分；覆盖率和精确率都允许 1px 邻域。
TemplateScore score_at(const cv::Mat& binary, const std::vector<std::vector<uint8_t>>& tmpl, int x,
                       int y);

// 形状门：coverage/precision/score 是否都过 gate。
bool passes(const TemplateScore& score, const ShapeGate& gate);

// 固定在 anchor_y 锚点、x 全宽扫描；center_anchor=false 表示模板底边贴锚点线。
// gate 是初筛门（比复核门松）；coverage 先以同一门减 kResponseMargin 预筛，终审用精确 score_at。
std::vector<TemplateScore> scan_line(const cv::Mat& binary,
                                     const std::vector<std::vector<uint8_t>>& tmpl, int anchor_y,
                                     bool center_anchor, const ShapeGate& gate);

} // namespace aiaomr::measure::detail::templ
