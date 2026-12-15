#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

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
    // B6：raw gate 失败后进入 rescue 时，对应 trace 收集器下标（-1=无）；只观测。
    int trace_index{-1};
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

// 休止模板的 WZNCC 预生成：T=模板墨 0/1；W=墨 1.0、1px 过渡 0.6、3px 外环软带 0.2。
// 与符头共用思路：附着谱线/符干/beam 的墨迹落在过渡/软带，不会主导分数；外圈被填满
// （黑块/梁端）仍有 0.2 权重惩罚。谱线整行全黑时在复核内再降权到 0.25。
struct RestTemplateMasks {
    cv::Mat templ;  // CV_32F 0/1
    cv::Mat weight; // CV_32F
};

RestTemplateMasks build_rest_masks(const std::vector<std::vector<uint8_t>>& tmpl);

// 休止救援加权 ZNCC（模板窗口在 (x,y)）：二值目标转 0/1 墨强度，并把“窗口内整行全黑”
// 的行标为降权掩码（factor=0.25）；分数本身走共享核心 wzncc::weighted_zncc。
// 空模板/越界返回 0；单独暴露给测试做旧公式逐位对拍。
double rest_weighted_zncc(const cv::Mat& binary, const RestTemplateMasks& masks, int x, int y);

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
// trace 非空时收集 rescue 规则评估（B6 只观测），target/cell 写入 trace；被拒/命中的
// rescue 尝试都记录，accepted 由 merge_template_rests 按最终是否并入 rests 回填。
std::vector<TemplateScore> scan_line(const cv::Mat& binary,
                                     const std::vector<std::vector<uint8_t>>& tmpl, int anchor_y,
                                     bool center_anchor, bool low_hook = false,
                                     std::vector<DecisionTrace>* trace = nullptr,
                                     std::string_view target = {}, int cell = 0);

} // namespace aiaomr::measure::detail::rest
