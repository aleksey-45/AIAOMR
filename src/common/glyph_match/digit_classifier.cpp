#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

// TAB 品数 0-9（+闷音 X）同高软模板分类器（原 measure/tab/tab_glyphs.cpp 迁入）。
//
// 归一化口径（与 include/aiaomr/measure/api.hpp 文件头一致）：
//   1) 输入是数字块 bbox 内的二值墨迹 mask（裁片灰度按墨/纸中点切分，1=墨、0=纸）；
//   2) 保持长宽比 area-average 缩放到 16x24 画布（letterbox），非字形区域 padding 为 0；
//   3) 字形在画布内居中；
//   4) 对整张 16x24 做 5 抽头可分离高斯（σ≈0.8，系数 1/16-4/16-6/16-4/16-1/16，边缘复制）；
//   5) 画布做 L2 归一，与模板做 cosine；accept_min/margin_min 双闸（第一名分下限 +
//      第一名与第二名分差下限）都过才接受，否则不猜。
//
// 模板数据（tab_soft_digit_templates()）每类 3 个：1 个中心模板 + 2 个差异较大的特殊变体
// （D4/D9 去重后各 2 个）。分类时每类取全部变体的最高分。5/6、6/8 防混淆特判与双闸保留在
// 类内不改行为；GlyphMatch.scores 另暴露未施加特判的原始 11 维类余弦分。
// 括号不是品数字形，由 tab_digits 按形状剥离，不进本分类器。

namespace aiaomr::common::glyph_match {
namespace {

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

} // namespace

GlyphClassifier::GlyphClassifier()
    : canvas_width_(kDigitCanvasWidth), canvas_height_(kDigitCanvasHeight) {
    // 0-9 每类 3 个（1 中心 + 2 特殊；4/9 各 2 个去重后），另加闷音 X（label=10）。
    // tab_soft_digit_templates() 已按“先 28 个数字、再 3 个 X”的确定顺序合并；按 label 分发后，
    // 每类模板顺序与旧实现 append_soft(soft) 再 append_soft(mute) 完全相同。
    for (const common::GlyphTemplate& item : tab_soft_digit_templates()) {
        std::vector<float> canvas = common::decode_glyph_template(item);
        Template tmpl;
        tmpl.norm = l2_norm(canvas);
        tmpl.canvas = std::move(canvas);
        digits_[static_cast<std::size_t>(std::clamp(item.label, 0, kDigitClassCount - 1))]
            .push_back(std::move(tmpl));
    }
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

GlyphMatch GlyphClassifier::classify(const std::vector<uint8_t>& mask, int mask_width,
                                     int mask_height, double accept_min, double margin_min,
                                     bool allow_mute) const {
    GlyphMatch match;
    // scores 是未施加特判的原始类余弦分；未启用类显式填 -infinity（allow_mute=false 时第 10 位）。
    match.scores.fill(-std::numeric_limits<double>::infinity());
    const int class_count = allow_mute ? kDigitClassCount : kDigitClassCount - 1;
    for (int digit = 0; digit < class_count; ++digit) {
        match.scores[static_cast<std::size_t>(digit)] = 0.0;
    }
    const std::vector<float> normalized = normalize_glyph_mask_5tap(mask, mask_width, mask_height);
    const double normalized_norm = l2_norm(normalized);
    if (normalized_norm <= 0.0) {
        return match;
    }
    for (int digit = 0; digit < class_count; ++digit) {
        double best = 0.0;
        for (const Template& tmpl : digits_[static_cast<std::size_t>(digit)]) {
            best = std::max(best, cosine(normalized, normalized_norm, tmpl.canvas, tmpl.norm));
        }
        match.scores[static_cast<std::size_t>(digit)] = best;
    }
    double best_score = -1.0;
    double second_score = -1.0;
    int second_digit = -1;
    for (int digit = 0; digit < class_count; ++digit) {
        const double score = match.scores[static_cast<std::size_t>(digit)];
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
        ((match.digit == 6 && second_digit == 5) || (match.digit == 5 && second_digit == 6))) {
        const double coverage_5 = glyph_signature_coverage(normalized, signature_5_);
        const double coverage_6 = glyph_signature_coverage(normalized, signature_6_);
        bool decided = false;
        int chosen = -1;
        if (coverage_5 >= 0.0 && coverage_6 >= 0.0 && std::abs(coverage_5 - coverage_6) >= 0.10) {
            chosen = coverage_5 > coverage_6 ? 5 : 6;
            decided = true;
        } else {
            const int top_rows = std::max(1, canvas_height_ * 2 / 5);
            int top_bar = 0;
            for (int y = 0; y < top_rows; ++y) {
                int run = 0;
                for (int x = 0; x < canvas_width_; ++x) {
                    run +=
                        normalized[static_cast<std::size_t>(y) * canvas_width_ + x] > 0.1f ? 1 : 0;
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

} // namespace aiaomr::common::glyph_match
