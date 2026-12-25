#pragma once

// 共用 glyph 匹配内核（T02，2026-12-23）：binary F1（1px 容差）与 soft 加权 ZNCC。
// 只做重采样/评分/扫描等数学与几何；**不预设阈值**，gate 由调用方（rest / clef / key /
// accidental）给出。图像用行主序视图（binary 非 0 即墨；soft 为 [0,1] 墨浓度），模板用 row-major
// 0/1 或 float 画布；不依赖 cv::Mat（measure 适配层在 src/measure/internal/template_match.hpp）。
// 本轮从 measure 迁入：rest 的 binary F1 内核、head 的 weighted_zncc 数学；行为保持。
// 实现：src/common/glyph_match/{binary_f1,soft_zncc}.cpp。

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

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

} // namespace aiaomr::common::glyph_match
