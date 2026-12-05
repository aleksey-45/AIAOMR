#pragma once

#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

// 休止模板的匹配内核：模板位图重采样、1px 容差评分、锚点行扫描 + NMS。
// 只允许 src/measure/staff/ 内 include。

namespace aiaomr::measure::detail::rest {

struct TemplateScore {
    int x{0};
    int y{0};
    int w{0};
    int h{0};
    double coverage{0.0};
    double precision{0.0};
    double score{0.0};
    // 诊断：raw 模板分 vs 加权 ZNCC（rescued 时 score 仍保留原几何分，便于下游排序）。
    double raw_score{0.0};
    double weighted_ncc{0.0};
};

// 把 deg=17 基准模板按目标宽度/高度最近邻缩放。
std::vector<std::vector<uint8_t>> resample_template(const char* const* rows, int base_w, int base_h,
                                                    int width, int height);

// 在 (x,y) 处对二值目标评分；覆盖率和精确率都允许 1px 邻域。
TemplateScore score_at(const cv::Mat& binary, const std::vector<std::vector<uint8_t>>& tmpl, int x,
                       int y);

// 整张响应图：把 score_at 的 coverage/precision 用 OpenCV 相关一次性算好。
// 语义与 score_at 逐位一致（整数计数，0 边界 3x3 邻域），仅坐标域为
// [0, cols-w] x [0, rows-h]。
struct RestResponse {
    cv::Mat coverage;   // CV_32F，模板墨下的膨胀二值和（整数计数）
    cv::Mat explained;  // CV_32F，目标墨下的膨胀模板和（整数计数）
    cv::Mat target_ink; // CV_32S，积分图，尺寸 (rows+1) x (cols+1)
    int width{0};
    int height{0};
    int template_ink{0};

    TemplateScore score_at(int x, int y) const;
};

RestResponse build_rest_response(const cv::Mat& binary,
                                 const std::vector<std::vector<uint8_t>>& tmpl);

// 严格形状门（coverage/precision/score）。
bool accepts(const TemplateScore& score);

// 16/32 的“额外钩”门：额外钩与底钩共用同一字形，precision 会被上方钩的墨迹压低。
bool accepts_hook(const TemplateScore& score);

// 16/32 的“最底钩”门：底钩和普通字形一样严格，只略微放宽 precision，
// 因为底钩旁边往往紧贴音符/符尾的墨迹。
bool accepts_low_hook(const TemplateScore& score);

// 固定在 anchor_y 锚点、x 全宽扫描；center_anchor=false 表示模板底边贴锚点线。
// low_hook=true 时用 accepts_low_hook 而不是 accepts。
std::vector<TemplateScore> scan_line(const cv::Mat& binary,
                                     const std::vector<std::vector<uint8_t>>& tmpl, int anchor_y,
                                     bool center_anchor, bool low_hook = false);

} // namespace aiaomr::measure::detail::rest
