#pragma once

// TAB 数字字形分类（M3b）：0-9 模板匹配 + 双闸（模板分下限 / 第一、第二名分差）。
// 模板数据 = 16x24 旧印刷号二值模板（复用 skeleton printed_chain 的数据，不 include 其内部头）
// + P 三曲实测软模板（来源见 tab_glyphs.cpp 注释）；只用 0-9，不需要五线谱记号。
// 内部头，只允许 src/measure/ 内 include。

#include <array>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// 单个字形的分类结果；accepted=false 表示判不准（digit=-1，调用方不得猜）。
struct GlyphMatch {
    int digit{-1};         // 0..9；-1 = 不可读
    double score{0.0};     // 最佳类别的模板分（0..1，各类取变体最大值）
    double margin{0.0};    // 最佳与次佳类别的分差（0..1）
    bool accepted{false};  // score >= accept_min 且 margin >= margin_min
};

// 0-9 模板分类器。画布尺寸取 thresholds.glyphs.template_width/height（默认 16x24）；
// 构造成本低（几十个 16x24 画布），按裁片构造即可，不持有外部引用、无全局可变状态。
class GlyphClassifier {
public:
    GlyphClassifier(int canvas_width, int canvas_height);

    // mask：字形墨迹掩码（0=纸、非 0=墨），mask_width/mask_height 为外接框像素。
    GlyphMatch classify(const std::vector<uint8_t>& mask, int mask_width, int mask_height,
                        double accept_min, double margin_min) const;

    int canvas_width() const { return canvas_width_; }
    int canvas_height() const { return canvas_height_; }

private:
    struct Template {
        std::vector<float> canvas;  // 画布尺寸的归一化灰度（0..1）
        double norm{0.0};           // canvas 的 L2 范数
    };

    int canvas_width_{16};
    int canvas_height_{24};
    std::array<std::vector<Template>, 10> digits_;
};

// 等比 letterbox 到画布 + 5 抽头高斯模糊（σ≈0.8，与旧 v0 tab/glyphs.py::normalize 一致）。
std::vector<float> normalize_glyph_mask(const std::vector<uint8_t>& mask, int mask_width,
                                        int mask_height, int canvas_width, int canvas_height);

// 旧印刷号 0-9 的 16x24 二值位图（1=墨）；合成页工厂与模板绘制共用。
const std::array<uint8_t, 16 * 24>& old_digit_bitmap(int digit);

// 在 RGB 图上按目标高度画模板数字（最近邻放大，value=笔画灰度）；返回实际绘制框。
common::Rect draw_digit_glyph(common::Image& image, int x, int y, int height_px, int digit,
                              uint8_t value = 0);

}  // namespace aiaomr::measure::detail
