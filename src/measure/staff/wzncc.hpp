#pragma once

// measure/staff 内部共享：加权 ZNCC（模板匹配核心）。符头与休止共用这一份数学实现；
// 权重图、谱线/整行降权、归一化与退化边界只在这里定义。只允许 src/measure/staff/ 内 include。

#include <opencv2/core.hpp>

namespace aiaomr::measure::detail::wzncc {

// 加权 ZNCC：Σw(I−μI)(T−μT) / sqrt(Σw(I−μI)²·Σw(T−μT)²)。
// ink_patch/templ_image/weight 均为 CV_32F 且同尺寸；weight 是模板预生成软权重图
// （墨 1.0、1px 过渡 0.6、外环软带 0.2、更外围 0；空心头洞 0.5）。
// weight_mask 非空（CV_8U、与模板同尺寸）时，mask 非 0 像素的权重再乘 weight_mask_factor：
// 符头侧传谱线像素、休止侧传“模板窗口内整行全黑”像素，避免谱线/横梁把分数拉低或抬高。
// 退化边界与原两份实现一致：空/尺寸不一致 → 0；w <= 1e-4 跳过；Σw <= 1e-6 → 0；
// 分母 <= 1e-12（常量图/零方差）→ 0。
double weighted_zncc(const cv::Mat& ink_patch, const cv::Mat& templ_image, const cv::Mat& weight,
                     const cv::Mat* weight_mask = nullptr, double weight_mask_factor = 1.0);

} // namespace aiaomr::measure::detail::wzncc
