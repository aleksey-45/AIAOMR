#pragma once

// 模板分类器的归一化画布尺寸：内部实现常量，不可配置。
inline constexpr int kGlyphCanvasWidth = 16;
inline constexpr int kGlyphCanvasHeight = 24;

// TAB 数字字形分类（M3-TAB）：0-9 模板匹配 + 双闸（模板分下限 / 第一、第二名分差）。
// 模板数据 = 0-9 每类 3 个 16x24 软模板（1 中心 + 2 特殊变体）+ 闷音 X 3 个。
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
// X 相对最佳数字的最小领先分：P/V 实测（16 个真 X、4215 个数字分量）X-数字分差
// 真 X 为 0.192–0.250、数字最高 -0.130；取 0.10 落在间隔内，两侧各留 ≥0.09 余量。
inline constexpr double kMuteOverDigitMarginMin = 0.10;

struct GlyphMatch {
    int digit{-1};         // 0..9 = 品数，10 = X（mute）；-1 = 不可读
    double score{0.0};     // 最佳类别的模板分（0..1，各类取变体最大值）
    double margin{0.0};    // 最佳与次佳类别的分差（0..1）
    bool accepted{false};  // score >= accept_min 且 margin >= margin_min
};

// 评分门控：只有单候选、非括号、X 假设 accepted 且明显优于最佳数字（领先 >= margin_min，
// 或数字假设本就不可接受）时才判 mute；否则走数字假设（不猜）。
bool mute_gate_accepts(const GlyphMatch& digit_match, const GlyphMatch& any_match,
                       bool single_candidate, double margin_min = kMuteOverDigitMarginMin);

// 0-9 模板分类器。归一化画布固定 16x24（内部常量）；
// 模板库只保留统一软模板；构造成本低（几十个 16x24 画布），按裁片构造即可，
// 不持有外部引用、无全局可变状态。
class GlyphClassifier {
public:
    GlyphClassifier();

    // mask：字形墨迹掩码（0=纸、非 0=墨），mask_width/mask_height 为外接框像素。
    // allow_mute=false 时只分类 0–9；allow_mute=true 时额外纳入类别 10（X）。
    // 调用方须同时取两次结果，仅当单候选、非括号且 X 明显优于最佳数字时才判 mute
    // （门控见 mute_gate_accepts，标定见 kMuteOverDigitMarginMin），避免 X 模板抢走数字。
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
    // 6/8 防混淆（负向证据）：与 5/6 同一 16x24 归一化画布；6 与 8 互相统计判别性像素。
    std::vector<float> signature_6_vs_8_;
    std::vector<float> signature_8_vs_6_;
};

// 等比 letterbox 到画布 + 5 抽头高斯模糊（σ≈0.8，与旧 v0 tab/glyphs.py::normalize 一致）。
std::vector<float> normalize_glyph_mask(const std::vector<uint8_t>& mask, int mask_width,
                                        int mask_height, int canvas_width, int canvas_height);

// 归一化画布上的判别性像素覆盖率：signature 有效像素中 normalized > 0.15 的比例；
// 有效像素 < 8 返回 -1（与既有 5/6 覆盖率口径一致）。
double glyph_signature_coverage(const std::vector<float>& normalized,
                                const std::vector<float>& signature);

// 6/8 判别性覆盖率决策：两侧覆盖率有效且差 >= 0.10 时返回 6 或 8，否则返回 -1（不猜）。
// 与 5/6 的覆盖率分支同口径；6/8 不沿用 5/6 的 top_bar 回退（8 没有 5 的顶横杠特征）。
int glyph_pair_68_choice(double coverage_6, double coverage_8);

}  // namespace aiaomr::measure::detail
