#pragma once

// TAB 数字字形分类（M3-TAB）：0-9 模板匹配 + 双闸（模板分下限 / 第一、第二名分差）。
// 模板数据 = 16x24 旧印刷号二值模板（旧项目 hex；构造时额外生成膨胀 1/2 次变体）
// + P 三曲实测软模板（truth 反推 k-means 变体）；video_scale=true 时再追加 V/hanabi 视频尺度
// 实测软模板（V 字形更细，P 模板 gate 通过率不足）。只用 0-9。
// 归一化：bbox 二值 mask → 保持长宽比 area-average 缩放到 16x24（letterbox/padding 0）
// → 居中 → 整张 5 抽头高斯 σ≈0.8 → L2 → cosine；详细口径见 tab_glyphs.cpp 文件头。
// 内部头，只允许 src/measure/ 内 include。

#include <array>
#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail {

// 单个字形的分类结果；accepted=false 表示判不准（digit=-1，调用方不得猜）。
// 模板类别数：0..9 = 品数，10 = 闷音 X。
constexpr int kGlyphClassCount = 11;
constexpr int kMuteLabel = 10;

struct GlyphMatch {
    int digit{-1};         // 0..9 = 品数，10 = X（mute）；-1 = 不可读
    double score{0.0};     // 最佳类别的模板分（0..1，各类取变体最大值）
    double margin{0.0};    // 最佳与次佳类别的分差（0..1）
    bool accepted{false};  // score >= accept_min 且 margin >= margin_min
};

// 0-9 模板分类器。画布尺寸取 thresholds.glyphs.template_width/height（默认 16x24）；
// video_scale=true 时模板库在 P 软模板之外追加 V/hanabi 实测软模板（视频尺度字形更细；
// P 路径不追加，保证 P 行为不变）。构造成本低（几十个 16x24 画布），按裁片构造即可，
// 不持有外部引用、无全局可变状态。
class GlyphClassifier {
public:
    GlyphClassifier(int canvas_width, int canvas_height, bool video_scale = false);

    // mask：字形墨迹掩码（0=纸、非 0=墨），mask_width/mask_height 为外接框像素。
    // allow_mute=true 时才把类别 10（X）纳入分类；普通数字字形不参与 X 类别，避免 X 模板
    // 抢走本应读成数字的字形（只有 X 候选带才允许判 mute）。
    GlyphMatch classify(const std::vector<uint8_t>& mask, int mask_width, int mask_height,
                        double accept_min, double margin_min, bool allow_mute = false) const;

    int canvas_width() const { return canvas_width_; }
    int canvas_height() const { return canvas_height_; }

private:
    struct Template {
        std::vector<float> canvas;  // 画布尺寸的归一化灰度（0..1）
        double norm{0.0};           // canvas 的 L2 范数
    };

    int canvas_width_{16};
    int canvas_height_{24};
    std::array<std::vector<Template>, kGlyphClassCount> digits_;
    // 5/6 防混淆（负向证据）：只对 5 与 6 统计相对对方的判别性像素。
    std::vector<float> signature_5_;
    std::vector<float> signature_6_;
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
