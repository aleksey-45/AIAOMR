#pragma once

// 共用 glyph 匹配内核（T02，2026-12-23）：binary F1（1px 容差）与 soft 加权 ZNCC。
// 只做重采样/评分/扫描等数学与几何；**不预设阈值**，gate 由调用方（rest / clef / key /
// accidental）给出。图像用行主序视图（binary 非 0 即墨；soft 为 [0,1] 墨浓度），模板用 row-major
// 0/1 或 float 画布；不依赖 cv::Mat。
// 本轮从 measure 迁入：rest 的 binary F1 内核、head 的 weighted_zncc 数学；行为保持。
// 2027-01-01 收拢印刷数字单字识别：TAB 软模板分类器 GlyphClassifier（含 5/6、6/8 特判）、
// skeleton 印刷号三粗细模板匹配与计数大字孔洞先验；模板数据在 digit_templates.cpp 与
// printed_digit_matcher.cpp，统一输出 GlyphMatch（scores 为未施加特判的原始 11 维类余弦分）。
// 实现：src/common/glyph_match/{binary_f1,soft_zncc,digit_normalize,digit_templates,
// digit_classifier,printed_digit_matcher}.cpp。

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "aiaomr/common/glyph_template.hpp"

namespace aiaomr::common::glyph_match {

struct BinaryImageView {
    const std::uint8_t* data{nullptr};
    int width{0};
    int height{0};
    int stride{0}; // bytes per row (>= width)

    bool empty() const {
        return data == nullptr || width <= 0 || height <= 0;
    }
    std::uint8_t at(int x, int y) const {
        return data[static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) +
                    static_cast<std::size_t>(x)];
    }
};

// 行主序 float 视图；stride 以 float 元素计（>= width）。
struct FloatImageView {
    const float* data{nullptr};
    int width{0};
    int height{0};
    int stride{0};

    bool empty() const {
        return data == nullptr || width <= 0 || height <= 0;
    }
    float at(int x, int y) const {
        return data[static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) +
                    static_cast<std::size_t>(x)];
    }
};

inline BinaryImageView binary_view(const std::vector<std::uint8_t>& pixels, int width, int height) {
    if (width <= 0 || height <= 0 ||
        pixels.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return {};
    }
    return BinaryImageView{pixels.data(), width, height, width};
}

inline FloatImageView float_view(const std::vector<float>& values, int width, int height) {
    if (width <= 0 || height <= 0 ||
        values.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height)) {
        return {};
    }
    return FloatImageView{values.data(), width, height, width};
}

// 行主序 8bit 灰度视图（0=纸，255=墨；计数软模板按 1-gray/255 取墨浓度）。
struct GrayImageView {
    const std::uint8_t* data{nullptr};
    int width{0};
    int height{0};
    int stride{0}; // bytes per row (>= width)

    bool empty() const {
        return data == nullptr || width <= 0 || height <= 0;
    }
    std::uint8_t at(int x, int y) const {
        return data[static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) +
                    static_cast<std::size_t>(x)];
    }
};

// 二值模板：tight 画布，0/1 行主序。clef/acc 的 tight 原型（含 alpha>1/255 的 fringe）直接
// 转成该画布；binary 取 alpha>=0.5（nibble>=8）。
struct BinaryTemplate {
    int width{0};
    int height{0};
    std::vector<std::uint8_t> pixels;

    bool empty() const {
        return width <= 0 || height <= 0 || pixels.empty();
    }
    std::uint8_t at(int x, int y) const {
        return pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                      static_cast<std::size_t>(x)];
    }
};

// 软模板：tight 画布，alpha 在 [0,1]（0=纸，1=墨）。
struct SoftTemplate {
    int width{0};
    int height{0};
    std::vector<float> alpha;

    bool empty() const {
        return width <= 0 || height <= 0 || alpha.empty();
    }
    float at(int x, int y) const {
        return alpha[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                     static_cast<std::size_t>(x)];
    }
};

struct TemplateScore {
    int x{0};
    int y{0};
    int w{0};
    int h{0};
    double coverage{0.0};
    double precision{0.0};
    double score{0.0};
};

// 形状门（coverage / precision / score，均 0..1）；只做比较，默认值全 1（最严）。
struct ShapeGate {
    double min_coverage{1.0};
    double min_precision{1.0};
    double min_score{1.0};
};

// ---- binary F1（1px 容差） ----

// 最近邻重采样：sx=min(base_w-1, x*base_w/width)（与旧 rest resample_template 一致）。
BinaryTemplate resample_binary_template(const BinaryTemplate& tmpl, int width, int height);
// 等比缩放：两轴乘同一 scale；glyph 分类不要用自由 (width,height) 拟合候选框。
BinaryTemplate resample_binary_template_uniform(const BinaryTemplate& tmpl, double scale);
BinaryTemplate resample_binary_rows(const char* const* rows, int base_width, int base_height,
                                    int width, int height, char ink = '#');

// 在 (x,y) 对二值目标评分：模板/目标 3x3 邻域（Chebyshev 1px 容差）下的
// coverage/precision/F1。越界、空模板或模板无墨返回全零 TemplateScore。
TemplateScore score_binary_at(BinaryImageView binary, const BinaryTemplate& tmpl, int x, int y);

bool passes(const TemplateScore& score, const ShapeGate& gate);

// 固定在 anchor_y 锚点、x 全宽扫描（center_anchor=false 时模板底边贴锚点线）；
// 候选只试 y±2，coverage 先用 gate.min_coverage - 1e-4 预筛，终审用 score_binary_at；
// 结果按 score 降序，x 中心距 < max(4, 已有宽度/2) 的命中被 NMS 压制。rest 行为等价。
std::vector<TemplateScore> scan_line_binary(BinaryImageView binary, const BinaryTemplate& tmpl,
                                            int anchor_y, bool center_anchor,
                                            const ShapeGate& gate);

// ---- soft 加权 ZNCC ----

// 软模板按目标尺寸重采样：缩小用面积、放大用双线性（与 T01 验证参考一致）。
SoftTemplate resample_soft_template(const SoftTemplate& tmpl, int width, int height);
SoftTemplate resample_soft_template_uniform(const SoftTemplate& tmpl, double scale);

// 加权 ZNCC：Σw(I−μI)(T−μT)/sqrt(Σw(I−μI)²·Σw(T−μT)²)。
// ink/templ 必须同尺寸；weight 为空时按均匀权重（T01 soft NCC 参考），非空时必须同尺寸；
// mask 非空时必须同尺寸，mask 非 0 处权重再乘 mask_factor。退化边界与 head wzncc 相同：
// 空/尺寸不符/Σw<=1e-6/分母<=1e-12 → 0。
double weighted_zncc(FloatImageView ink, FloatImageView templ, FloatImageView weight = {},
                     const BinaryImageView* mask = nullptr, double mask_factor = 1.0);

// 已裁好的软观测 patch：把软模板重采样到 ink 尺寸后做加权 ZNCC；weight 为空=均匀权重。
double soft_zncc_at(FloatImageView ink, const SoftTemplate& tmpl, FloatImageView weight = {});

// ---- 印刷数字单字识别（0-9 + X） ----

// 归一化画布：16x24、行优先、墨为高值。TAB 侧为 5 抽头高斯后的灰画布（分类器内再 L2）；
// skeleton 侧为 cv::resize(INTER_AREA) + GaussianBlur 后的画布（计数 soft 变体不模糊）。
inline constexpr int kDigitCanvasWidth = 16;
inline constexpr int kDigitCanvasHeight = 24;
inline constexpr int kDigitCanvasPixels = kDigitCanvasWidth * kDigitCanvasHeight;
inline constexpr int kDigitClassCount = 11;
inline constexpr int kMuteDigitLabel = 10;
// X 相对最佳数字的最小领先分：P/V 实测（16 个真 X、4215 个数字分量）X-数字分差
// 真 X 为 0.192–0.250、数字最高 -0.130；取 0.10 落在间隔内，两侧各留 ≥0.09 余量。
inline constexpr double kMuteOverDigitMarginMin = 0.10;
using DigitCanvas = std::array<float, kDigitCanvasPixels>;

// 单字识别统一结果。scores 为未施加 5/6、6/8 特判改写的原始类余弦分（0..9 为数字、10=X；
// 未启用/禁用类填 -infinity，数字模板与计数路径第 10 位恒为 -infinity）；
// digit/score/margin/accepted 为含原双闸与特判的最终判据结果。
struct GlyphMatch {
    int digit{-1};        // 0..9 = 品数/印刷号，10 = X（mute）；-1 = 不可读
    double score{0.0};    // 最佳类别的模板分（0..1，各类取变体最大值）
    double margin{0.0};   // 最佳与次佳类别的分差（0..1）
    bool accepted{false}; // 双闸（+特判）后的接受结果
    std::array<double, kDigitClassCount> scores{};
};

// TAB 0-9+X 模板分类器。归一化画布固定 16x24；模板来自 tab_soft_digit_templates()
// （每类若干变体取最高 cosine），5/6、6/8 防混淆特判与双闸保留在类内，行为与原实现一致。
// 构造成本低，按裁片构造即可；不持有外部引用、无全局可变状态。
class GlyphClassifier {
  public:
    GlyphClassifier();

    // mask：字形墨迹掩码（0=纸、非 0=墨），mask_width/mask_height 为外接框像素。
    // allow_mute=false 时只分类 0–9；allow_mute=true 时额外纳入类别 10（X）。
    // 调用方须同时取两次结果，仅当单候选、非括号且 X 明显优于最佳数字时才判 mute
    // （门控在 measure/tab/digits/blocks.cpp 的 mute_gate_accepts，标定见
    // kMuteOverDigitMarginMin），避免 X 模板抢走数字。
    GlyphMatch classify(const std::vector<std::uint8_t>& mask, int mask_width, int mask_height,
                        double accept_min, double margin_min, bool allow_mute = false) const;

    int canvas_width() const {
        return canvas_width_;
    }
    int canvas_height() const {
        return canvas_height_;
    }

  private:
    struct Template {
        std::vector<float> canvas; // 画布尺寸的归一化灰度（0..1）
        double norm{0.0};          // canvas 的 L2 范数
    };

    int canvas_width_{kDigitCanvasWidth};
    int canvas_height_{kDigitCanvasHeight};
    std::array<std::vector<Template>, kDigitClassCount> digits_;
    // 5/6 防混淆（负向证据）：只对 5 与 6 统计相对对方的判别性像素。
    std::vector<float> signature_5_;
    std::vector<float> signature_6_;
    // 6/8 防混淆（负向证据）：与 5/6 同一 16x24 归一化画布；6 与 8 互相统计判别性像素。
    std::vector<float> signature_6_vs_8_;
    std::vector<float> signature_8_vs_6_;
};

// TAB 侧归一化：等比 letterbox 到固定 16x24 + 5 抽头高斯（σ≈0.8，与旧 v0 tab/glyphs.py
// 一致），输出未 L2 的画布。mask 非 0 即墨。
std::vector<float> normalize_glyph_mask_5tap(const std::vector<std::uint8_t>& mask, int mask_width,
                                             int mask_height);

// skeleton 侧归一化（保持原 glyph.cpp 口径）：binary 0/255 mask → 16x24 灰度画布（INTER_AREA +
// GaussianBlur σ=0.8）；gray 原始灰度（0=纸、255=墨）→ 1-gray/255 后等比 letterbox，不模糊。
DigitCanvas normalize_digit_mask_cv(BinaryImageView mask);
DigitCanvas normalize_digit_soft_cv(GrayImageView gray);

// TAB 31 个 6bit 软模板（28 个数字 0..9 + 3 个闷音 X，label=10）；顺序确定，分类器按 label 分发。
const std::vector<common::GlyphTemplate>& tab_soft_digit_templates();
// skeleton 10 个二值打包模板（16x24，label=0..9）；印刷号/拍号数字共用。
const std::array<common::GlyphTemplate, 10>& text_digit_templates();
// 16x24 二值位图（1=墨），由 text_digit_templates() 解码；越界 digit 夹到 0..9。
const std::array<std::uint8_t, kDigitCanvasPixels>& digit_bitmap(int digit);

// 归一化画布上的判别性像素覆盖率：signature 有效像素中 normalized > 0.15 的比例；
// 有效像素 < 8 返回 -1（与既有 5/6 覆盖率口径一致）。
double glyph_signature_coverage(const std::vector<float>& normalized,
                                const std::vector<float>& signature);
// 6/8 判别性覆盖率决策：两侧覆盖率有效且差 >= 0.10 时返回 6 或 8，否则返回 -1（不猜）。
int glyph_pair_68_choice(double coverage_6, double coverage_8);

// 印刷号单字匹配：10 个数字 × 3 粗细变体取最高 cosine。scores[0..9] 为各类最高余弦分，
// scores[10] = -infinity；margin = 最佳 - 次佳（float 差转 double），accepted 为原双闸结果。
GlyphMatch classify_printed_digit(BinaryImageView mask, double accept_min, double margin_min);
// 计数大字单字读数：旧二值三变体 + 实测粗衬线软模板 + 孔洞先验；thresholds 的 digit_accept /
// hole_centroid_tol 以裸标量传入。scores[0..9] 为各类得分（孔洞不兼容未参比记 0），
// scores[10] = -infinity；digit 在 accepted 判断前更新，accepted = digit >= 1 且
// score >= accept_min。
GlyphMatch classify_count_glyph(BinaryImageView mask, GrayImageView gray, double accept_min,
                                double hole_centroid_tol);

// ---- 灰度模型后端 A/B（2027-01-03，装车选型）----
// 环境变量 AIAOMR_DIGIT_BACKEND：未设或 b0 = 原模板；mlp = MLP-64-NT；dualsvm = Dual-LinearSVM。
// 启用模型时，调用方对原始灰度裁片调用 classify_model_digit；未启用返回 nullopt，走原 B0 路径。
enum class DigitModelBackend { kBaseline, kMlp64Nt, kDualLinearSvm };
DigitModelBackend digit_model_backend();
// 灰度裁片（0=纸、255=墨）→ 训练同口径 16x24 灰度 → 当前后端的 11 类分/拒识分。
// allow_mute=true 时 11 类含 X；false 时只读数字，X 胜出即 accepted=false。未启用返回 nullopt。
std::optional<GlyphMatch> classify_model_digit(GrayImageView gray, bool allow_mute);

} // namespace aiaomr::common::glyph_match
