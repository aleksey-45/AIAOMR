#include "tab_glyphs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "tab_glyph_templates.hpp"

// M3-TAB：品数 0-9 字形分类（判据与分类逻辑；模板数据在 internal/tab_glyph_templates.cpp）。
//
// 归一化口径（与 api.hpp 文件头一致，用户重点确认）：
//   1) 输入是数字块 bbox 内的二值墨迹 mask（裁片灰度按墨/纸中点切分，1=墨、0=纸）；
//   2) 保持长宽比 area-average 缩放到 16x24 画布（letterbox），非字形区域 padding 为 0；
//   3) 字形在画布内居中；
//   4) 对整张 16x24 做 5 抽头可分离高斯（σ≈0.8，系数 1/16-4/16-6/16-4/16-1/16，边缘复制）；
//   5) 画布做 L2 归一，与模板做 cosine；accept_min/margin_min 双闸（第一名分下限 +
//      第一名与第二名分差下限）都过才接受，否则不猜。
//
// 模板数据（tab_glyph_templates.cpp）每类 3 个：1 个中心模板 + 2 个差异较大的特殊变体。
// 候选池来自 P 三曲实测、P/staff_gallery（GP8 600dpi）实测、旧印刷号二值模板多粗细、
// SVG 冷启动；离线按 16x24 余弦距离选中心（medoid）与两个最远来源变体。分类时每类取
// 3 个变体的最高分。归一化口径与上面完全一致（16x24 行优先、6bit 0x00–0x3f）。
// 括号不是品数字形，由 tab_digits 按形状剥离，不进本分类器。

namespace aiaomr::measure::detail {
namespace {

constexpr int kCanonicalWidth = 16;
constexpr int kCanonicalHeight = 24;
constexpr std::size_t kCanvasPixels =
    static_cast<std::size_t>(kCanonicalWidth) * static_cast<std::size_t>(kCanonicalHeight);
// 软模板量化位宽（每像素 2 个 hex 字符，0x00–0x3f）。
constexpr double kSoftLevels = 63.0;

int hex_nibble(char value) {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return 0;
}

// 软模板：每像素 2 个 hex 字符（6bit），行优先 16x24。
std::vector<float> decode_soft_canvas(std::string_view hex) {
    std::vector<float> canvas(kCanvasPixels, 0.0f);
    for (std::size_t index = 0; index < canvas.size(); ++index) {
        const std::size_t offset = index * 2;
        if (offset + 1 >= hex.size()) {
            break;
        }
        const int value = (hex_nibble(hex[offset]) << 4) | hex_nibble(hex[offset + 1]);
        canvas[index] = static_cast<float>(static_cast<double>(value) / kSoftLevels);
    }
    return canvas;
}

// 面积加权重采样（letterbox 目标尺寸接近原尺寸，逐目标像素计算，代价很小）。
std::vector<float> resize_canvas(const std::vector<float>& src, int src_width, int src_height,
                                 int dst_width, int dst_height) {
    std::vector<float> dst(
        static_cast<std::size_t>(dst_width) * static_cast<std::size_t>(dst_height), 0.0f);
    if (src_width <= 0 || src_height <= 0 || dst_width <= 0 || dst_height <= 0) {
        return dst;
    }
    for (int y = 0; y < dst_height; ++y) {
        const double sy0 = static_cast<double>(y) * src_height / dst_height;
        const double sy1 = static_cast<double>(y + 1) * src_height / dst_height;
        const int iy0 = static_cast<int>(std::floor(sy0));
        const int iy1 = std::min(src_height, static_cast<int>(std::ceil(sy1)));
        for (int x = 0; x < dst_width; ++x) {
            const double sx0 = static_cast<double>(x) * src_width / dst_width;
            const double sx1 = static_cast<double>(x + 1) * src_width / dst_width;
            const int ix0 = static_cast<int>(std::floor(sx0));
            const int ix1 = std::min(src_width, static_cast<int>(std::ceil(sx1)));
            double sum = 0.0;
            double weight = 0.0;
            for (int iy = iy0; iy < iy1; ++iy) {
                const double cy = std::min(static_cast<double>(iy + 1), sy1) -
                                  std::max(static_cast<double>(iy), sy0);
                if (cy <= 0.0) {
                    continue;
                }
                for (int ix = ix0; ix < ix1; ++ix) {
                    const double cx = std::min(static_cast<double>(ix + 1), sx1) -
                                      std::max(static_cast<double>(ix), sx0);
                    if (cx <= 0.0) {
                        continue;
                    }
                    sum += static_cast<double>(src[static_cast<std::size_t>(iy) * src_width + ix]) *
                           cy * cx;
                    weight += cy * cx;
                }
            }
            dst[static_cast<std::size_t>(y) * dst_width + x] =
                weight > 0.0 ? static_cast<float>(sum / weight) : 0.0f;
        }
    }
    return dst;
}

// 可分离 5 抽头高斯（σ≈0.8，系数 1/16-4/16-6/16-4/16-1/16），边缘复制。
void blur5(std::vector<float>& canvas, int width, int height) {
    constexpr std::array<float, 5> kKernel = {1.0f / 16.0f, 4.0f / 16.0f, 6.0f / 16.0f,
                                              4.0f / 16.0f, 1.0f / 16.0f};
    std::vector<float> temp(canvas.size(), 0.0f);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float sum = 0.0f;
            for (int delta = -2; delta <= 2; ++delta) {
                const int source = std::clamp(x + delta, 0, width - 1);
                sum += kKernel[static_cast<std::size_t>(delta + 2)] *
                       canvas[static_cast<std::size_t>(y) * width + source];
            }
            temp[static_cast<std::size_t>(y) * width + x] = sum;
        }
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float sum = 0.0f;
            for (int delta = -2; delta <= 2; ++delta) {
                const int source = std::clamp(y + delta, 0, height - 1);
                sum += kKernel[static_cast<std::size_t>(delta + 2)] *
                       temp[static_cast<std::size_t>(source) * width + x];
            }
            canvas[static_cast<std::size_t>(y) * width + x] = sum;
        }
    }
}

double l2_norm(const std::vector<float>& values) {
    double sum = 0.0;
    for (const float value : values) {
        sum += static_cast<double>(value) * value;
    }
    return std::sqrt(sum);
}

double cosine(const std::vector<float>& left, double left_norm, const std::vector<float>& right,
              double right_norm) {
    if (left_norm <= 0.0 || right_norm <= 0.0) {
        return 0.0;
    }
    double dot = 0.0;
    for (std::size_t index = 0; index < left.size() && index < right.size(); ++index) {
        dot += static_cast<double>(left[index]) * right[index];
    }
    return dot / (left_norm * right_norm);
}

}  // namespace

GlyphClassifier::GlyphClassifier()
    : canvas_width_(kGlyphCanvasWidth), canvas_height_(kGlyphCanvasHeight) {
    // 0-9 每类 3 个（1 中心 + 2 特殊），另加闷音 X。
    const auto append_soft = [this](const std::vector<SoftTemplateHex>& source) {
        for (const SoftTemplateHex& item : source) {
            std::vector<float> canvas = decode_soft_canvas(item.hex);
            if (canvas_width_ != kCanonicalWidth || canvas_height_ != kCanonicalHeight) {
                canvas = resize_canvas(canvas, kCanonicalWidth, kCanonicalHeight, canvas_width_,
                                       canvas_height_);
            }
            Template tmpl;
            tmpl.norm = l2_norm(canvas);
            tmpl.canvas = std::move(canvas);
            digits_[static_cast<std::size_t>(std::clamp(item.digit, 0, kGlyphClassCount - 1))].push_back(
                std::move(tmpl));
        }
    };
    append_soft(soft_digit_hex());
    // 闷音 X：和数字走同一条分类链，标签 10（旧 v0 口径）。
    append_soft(mute_digit_hex());
    // 5/6 防混淆（负向证据）：只对 5 与 6 统计"相对对方"的判别性像素——
    // 5templates 有墨而 6templates 无墨的像素给 5 加分，反之给 6 加分。
    const std::size_t pixel_count =
        static_cast<std::size_t>(canvas_width_) * static_cast<std::size_t>(canvas_height_);
    std::vector<float> max5(pixel_count, 0.0f);
    std::vector<float> max6(pixel_count, 0.0f);
    for (const Template& tmpl : digits_[5]) {
        for (std::size_t px = 0; px < pixel_count; ++px) {
            max5[px] = std::max(max5[px], tmpl.canvas[px]);
        }
    }
    for (const Template& tmpl : digits_[6]) {
        for (std::size_t px = 0; px < pixel_count; ++px) {
            max6[px] = std::max(max6[px], tmpl.canvas[px]);
        }
    }
    signature_5_.assign(pixel_count, 0.0f);
    signature_6_.assign(pixel_count, 0.0f);
    for (std::size_t px = 0; px < pixel_count; ++px) {
        if (max5[px] >= 0.45f && max6[px] <= 0.10f) {
            signature_5_[px] = 1.0f;
        }
        if (max6[px] >= 0.45f && max5[px] <= 0.10f) {
            signature_6_[px] = 1.0f;
        }
    }
    // 6/8 防混淆（负向证据）：只对 6 与 8 统计“相对对方”的判别性像素；与 5/6 同一
    // 16x24 归一化画布、同一 0.45/0.10 阈值口径。8 无 5 的顶横杠，因此只走覆盖率。
    std::vector<float> max8(pixel_count, 0.0f);
    for (const Template& tmpl : digits_[8]) {
        for (std::size_t px = 0; px < pixel_count; ++px) {
            max8[px] = std::max(max8[px], tmpl.canvas[px]);
        }
    }
    signature_6_vs_8_.assign(pixel_count, 0.0f);
    signature_8_vs_6_.assign(pixel_count, 0.0f);
    for (std::size_t px = 0; px < pixel_count; ++px) {
        if (max6[px] >= 0.45f && max8[px] <= 0.10f) {
            signature_6_vs_8_[px] = 1.0f;
        }
        if (max8[px] >= 0.45f && max6[px] <= 0.10f) {
            signature_8_vs_6_[px] = 1.0f;
        }
    }
}

bool mute_gate_accepts(const GlyphMatch& digit_match, const GlyphMatch& any_match,
                       bool single_candidate, double margin_min) {
    if (!single_candidate) {
        return false;
    }
    if (!any_match.accepted || any_match.digit != kMuteLabel) {
        return false;
    }
    return any_match.margin >= margin_min || !digit_match.accepted;
}

GlyphMatch GlyphClassifier::classify(const std::vector<uint8_t>& mask, int mask_width,
                                     int mask_height, double accept_min, double margin_min,
                                     bool allow_mute) const {
    GlyphMatch match;
    const std::vector<float> normalized =
        normalize_glyph_mask(mask, mask_width, mask_height, canvas_width_, canvas_height_);
    const double normalized_norm = l2_norm(normalized);
    if (normalized_norm <= 0.0) {
        return match;
    }
    std::array<double, kGlyphClassCount> scores{};
    const int class_count = allow_mute ? kGlyphClassCount : kGlyphClassCount - 1;
    for (int digit = 0; digit < class_count; ++digit) {
        double best = 0.0;
        for (const Template& tmpl : digits_[static_cast<std::size_t>(digit)]) {
            best = std::max(best, cosine(normalized, normalized_norm, tmpl.canvas, tmpl.norm));
        }
        scores[static_cast<std::size_t>(digit)] = best;
    }
    double best_score = -1.0;
    double second_score = -1.0;
    int second_digit = -1;
    for (int digit = 0; digit < class_count; ++digit) {
        const double score = scores[static_cast<std::size_t>(digit)];
        if (score > best_score) {
            second_score = best_score;
            second_digit = match.digit;
            best_score = score;
            match.digit = digit;
        } else if (score > second_score) {
            second_score = score;
            second_digit = digit;
        }
    }
    match.score = best_score;
    match.margin = best_score - second_score;
    match.accepted = match.digit >= 0 && best_score >= accept_min && match.margin >= margin_min;
    // 5/6 防混淆：模板分接近时先用"相对对方的判别性像素覆盖率"做负向证据打分，
    // 覆盖率高者加分；两边都弱才退回结构特征（5 有顶横杠），仍不明确则拒收。
    if (!match.accepted && best_score >= accept_min && margin_min <= 0.05 &&
        ((match.digit == 6 && second_digit == 5) ||
         (match.digit == 5 && second_digit == 6))) {
        const double coverage_5 = glyph_signature_coverage(normalized, signature_5_);
        const double coverage_6 = glyph_signature_coverage(normalized, signature_6_);
        bool decided = false;
        int chosen = -1;
        if (coverage_5 >= 0.0 && coverage_6 >= 0.0 &&
            std::abs(coverage_5 - coverage_6) >= 0.10) {
            chosen = coverage_5 > coverage_6 ? 5 : 6;
            decided = true;
        } else {
            const int top_rows = std::max(1, canvas_height_ * 2 / 5);
            int top_bar = 0;
            for (int y = 0; y < top_rows; ++y) {
                int run = 0;
                for (int x = 0; x < canvas_width_; ++x) {
                    run += normalized[static_cast<std::size_t>(y) * canvas_width_ + x] > 0.1f
                               ? 1
                               : 0;
                }
                top_bar = std::max(top_bar, run);
            }
            if (top_bar >= canvas_width_ * 3 / 4) {
                chosen = 5;
                decided = true;
            } else if (top_bar <= canvas_width_ / 2) {
                chosen = 6;
                decided = true;
            }
        }
        if (decided) {
            match.digit = chosen;
            match.accepted = true;
            match.margin = std::max(match.margin, margin_min);
        }
    }
    // 6/8 防混淆（负向证据）：6 与 8 的模板分接近时，同样只用相对判别性像素覆盖率判定；
    // 与 5/6 同一 16x24 归一化画布/覆盖率口径，但 8 无顶横杠，不沿用 5/6 的 top_bar 回退：
    // 覆盖率不可判时保持拒收（不猜）。仅当仍未被接受的 6/8 近同分对进入。
    if (!match.accepted && best_score >= accept_min && margin_min <= 0.05 &&
        ((match.digit == 6 && second_digit == 8) || (match.digit == 8 && second_digit == 6))) {
        const double coverage_6 = glyph_signature_coverage(normalized, signature_6_vs_8_);
        const double coverage_8 = glyph_signature_coverage(normalized, signature_8_vs_6_);
        const int chosen = glyph_pair_68_choice(coverage_6, coverage_8);
        if (chosen >= 0) {
            match.digit = chosen;
            match.accepted = true;
            match.margin = std::max(match.margin, margin_min);
        }
    }
    return match;
}

std::vector<float> normalize_glyph_mask(const std::vector<uint8_t>& mask, int mask_width,
                                        int mask_height, int canvas_width, int canvas_height) {
    std::vector<float> canvas(
        static_cast<std::size_t>(std::max(0, canvas_width)) *
            static_cast<std::size_t>(std::max(0, canvas_height)),
        0.0f);
    if (mask_width <= 0 || mask_height <= 0 || canvas_width <= 0 || canvas_height <= 0 ||
        mask.size() <
            static_cast<std::size_t>(mask_width) * static_cast<std::size_t>(mask_height)) {
        return canvas;
    }
    std::vector<float> source(mask.begin(), mask.begin() + static_cast<std::ptrdiff_t>(mask_width) *
                                                          mask_height);
    for (float& value : source) {
        value = value != 0 ? 1.0f : 0.0f;
    }
    const double scale = std::min(static_cast<double>(canvas_width) / mask_width,
                                  static_cast<double>(canvas_height) / mask_height);
    const int resized_width =
        std::clamp(static_cast<int>(std::lround(mask_width * scale)), 1, canvas_width);
    const int resized_height =
        std::clamp(static_cast<int>(std::lround(mask_height * scale)), 1, canvas_height);
    const std::vector<float> resized =
        resize_canvas(source, mask_width, mask_height, resized_width, resized_height);
    const int offset_x = (canvas_width - resized_width) / 2;
    const int offset_y = (canvas_height - resized_height) / 2;
    for (int y = 0; y < resized_height; ++y) {
        for (int x = 0; x < resized_width; ++x) {
            canvas[static_cast<std::size_t>(offset_y + y) * canvas_width + offset_x + x] =
                resized[static_cast<std::size_t>(y) * resized_width + x];
        }
    }
    blur5(canvas, canvas_width, canvas_height);
    return canvas;
}

double glyph_signature_coverage(const std::vector<float>& normalized,
                                const std::vector<float>& signature) {
    int total = 0;
    int covered = 0;
    for (std::size_t px = 0; px < signature.size(); ++px) {
        if (signature[px] <= 0.0f) {
            continue;
        }
        ++total;
        if (normalized[px] > 0.15f) {
            ++covered;
        }
    }
    return total >= 8 ? static_cast<double>(covered) / total : -1.0;
}

int glyph_pair_68_choice(double coverage_6, double coverage_8) {
    if (coverage_6 < 0.0 || coverage_8 < 0.0) {
        return -1;
    }
    if (std::abs(coverage_6 - coverage_8) < 0.10) {
        return -1;
    }
    return coverage_6 > coverage_8 ? 6 : 8;
}

}  // namespace aiaomr::measure::detail
