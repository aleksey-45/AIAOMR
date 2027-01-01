#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "digit_templates_internal.hpp"

// skeleton 印刷号/计数大字单字匹配（原 skeleton/system/printed/{glyph,number_match,
// count_templates}.cpp 的模板匹配与孔洞判据原样迁入）：
// - 印刷号：10 个数字 × 3 个粗细变体（原二值/膨胀 1/膨胀 2）取最高 cosine，accept_min/margin_min
//   双闸；float 运算顺序与返回值与旧实现一致（score/margin 由 float 结果转 double）。
// - 计数大字：旧二值三变体 + 实测粗衬线软模板（7 个）；旧模板按孔洞数/孔心容差收窄候选，软模板
//   不靠孔洞门；digit >= 1 且 score >= accept_min 才接受。计数软模板数据/解码在
//   digit_templates.cpp（经 digit_templates_internal.hpp 共享）。

namespace aiaomr::common::glyph_match {
namespace {

// 旧 16x24 数字模板的 3 个粗细变体（原二值/膨胀 1/膨胀 2）与预算范数。
struct DigitTemplate {
    DigitCanvas raw{};
    DigitCanvas dilate1{};
    DigitCanvas dilate2{};
    float norm_raw{0.0f};
    float norm_dilate1{0.0f};
    float norm_dilate2{0.0f};
};

struct DigitSet {
    std::array<DigitTemplate, 10> digits{};
};

// 旧模板 16x24 掩码按行打包的 hex（skeleton_const.py::_TEXT_DIGITS_HEX）。
DigitCanvas dilate_once(const DigitCanvas& values) {
    DigitCanvas out{};
    for (int y = 0; y < kDigitCanvasHeight; ++y) {
        for (int x = 0; x < kDigitCanvasWidth; ++x) {
            float ink = 0.0f;
            for (int dy = -1; dy <= 1 && ink == 0.0f; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= kDigitCanvasHeight) {
                    continue;
                }
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= kDigitCanvasWidth) {
                        continue;
                    }
                    if (values[static_cast<std::size_t>(ny) * kDigitCanvasWidth + nx] > 0.5f) {
                        ink = 1.0f;
                        break;
                    }
                }
            }
            out[static_cast<std::size_t>(y) * kDigitCanvasWidth + x] = ink;
        }
    }
    return out;
}

std::array<std::uint8_t, kDigitCanvasPixels> decode_bits(const common::GlyphTemplate& glyph) {
    std::array<std::uint8_t, kDigitCanvasPixels> bits{};
    const std::vector<float> canvas = common::decode_glyph_template(glyph);
    for (std::size_t index = 0; index < bits.size(); ++index) {
        bits[index] = canvas[index] > 0.5f ? 1 : 0;
    }
    return bits;
}

// 以下两个函数保持旧 glyph.cpp 的 float 累加顺序（cosine 逐位一致）。
float l2_norm(const DigitCanvas& values) {
    float sum = 0.0f;
    for (const float value : values) {
        sum += value * value;
    }
    return std::sqrt(sum);
}

float cosine(const DigitCanvas& values, const DigitCanvas& tmpl, float tmpl_norm) {
    float dot = 0.0f;
    for (std::size_t index = 0; index < values.size(); ++index) {
        dot += values[index] * tmpl[index];
    }
    const float values_norm = l2_norm(values);
    if (values_norm <= 0.0f || tmpl_norm <= 0.0f) {
        return 0.0f;
    }
    return dot / (values_norm * tmpl_norm);
}

const DigitSet& digit_templates() {
    static const DigitSet set = [] {
        DigitSet built;
        for (std::size_t digit = 0; digit < built.digits.size(); ++digit) {
            const auto bits = decode_bits(text_digit_templates()[digit]);
            DigitTemplate& tmpl = built.digits[digit];
            for (std::size_t index = 0; index < bits.size(); ++index) {
                tmpl.raw[index] = static_cast<float>(bits[index]);
            }
            tmpl.dilate1 = dilate_once(tmpl.raw);
            tmpl.dilate2 = dilate_once(tmpl.dilate1);
            tmpl.norm_raw = l2_norm(tmpl.raw);
            tmpl.norm_dilate1 = l2_norm(tmpl.dilate1);
            tmpl.norm_dilate2 = l2_norm(tmpl.dilate2);
        }
        return built;
    }();
    return set;
}

// 旧模板的孔洞数/最大孔纵向重心（skeleton_templates.py::TEMPLATE_HOLES/_HOLE_CENTROIDS 的
// 离线计算结果）。重心 -1 表示没有内孔。
constexpr std::array<int, 10> kTemplateHoles = {1, 0, 0, 0, 1, 0, 1, 0, 2, 1};
constexpr std::array<float, 10> kTemplateHoleCentroid = {0.4792f, -1.0f,   -1.0f, -1.0f,   0.4506f,
                                                         -1.0f,   0.6663f, -1.0f, 0.7597f, 0.3005f};

cv::Mat binary_mat(const BinaryImageView& view) {
    if (view.empty()) {
        return {};
    }
    const int stride = std::max(view.width, view.stride);
    return cv::Mat(view.height, view.width, CV_8U, const_cast<std::uint8_t*>(view.data),
                   static_cast<std::size_t>(stride));
}

int mask_holes(const cv::Mat& mask) {
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(mask, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);
    int holes = 0;
    for (std::size_t index = 0; index < hierarchy.size(); ++index) {
        if (hierarchy[index][3] >= 0) {
            ++holes;
        }
    }
    return holes;
}

// 最大内孔的纵向重心（0=顶、1=底）；没有内孔返回 -1。
float largest_hole_centroid(const cv::Mat& mask) {
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(mask, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);
    double best_area = 0.0;
    float best_centroid = -1.0f;
    for (std::size_t index = 0; index < hierarchy.size(); ++index) {
        if (hierarchy[index][3] < 0) {
            continue;
        }
        const cv::Moments moments = cv::moments(contours[index]);
        if (moments.m00 <= best_area || moments.m00 <= 0.0) {
            continue;
        }
        best_area = moments.m00;
        best_centroid = static_cast<float>(moments.m01 / moments.m00 / mask.rows);
    }
    return best_centroid;
}

} // namespace

GlyphMatch classify_printed_digit(BinaryImageView mask, double accept_min, double margin_min) {
    const DigitCanvas normalized = normalize_digit_mask_cv(mask);
    const DigitSet& set = digit_templates();
    GlyphMatch match;
    match.scores.fill(-std::numeric_limits<double>::infinity());
    float best_score = 0.0f;
    float runner_up = 0.0f;
    int best_digit = -1;
    for (int digit = 0; digit < 10; ++digit) {
        const DigitTemplate& tmpl = set.digits[static_cast<std::size_t>(digit)];
        const float score = std::max({cosine(normalized, tmpl.raw, tmpl.norm_raw),
                                      cosine(normalized, tmpl.dilate1, tmpl.norm_dilate1),
                                      cosine(normalized, tmpl.dilate2, tmpl.norm_dilate2)});
        match.scores[static_cast<std::size_t>(digit)] = static_cast<double>(score);
        if (score > best_score) {
            runner_up = best_score;
            best_digit = digit;
            best_score = score;
        } else if (score > runner_up) {
            runner_up = score;
        }
    }
    match.digit = best_digit;
    match.score = static_cast<double>(best_score);
    match.margin = static_cast<double>(static_cast<float>(best_score - runner_up));
    match.accepted =
        best_digit >= 0 && best_score >= accept_min && (best_score - runner_up) >= margin_min;
    return match;
}

GlyphMatch classify_count_glyph(BinaryImageView mask, GrayImageView gray, double accept_min,
                                double hole_centroid_tol) {
    const DigitCanvas binary_canvas = normalize_digit_mask_cv(mask);
    const DigitCanvas soft_canvas = normalize_digit_soft_cv(gray);
    const cv::Mat mask_view = binary_mat(mask);
    const int holes = mask_view.empty() ? 0 : mask_holes(mask_view);
    const float centroid = mask_view.empty() ? -1.0f : largest_hole_centroid(mask_view);
    const DigitSet& old_set = digit_templates();
    GlyphMatch match;
    match.scores.fill(-std::numeric_limits<double>::infinity());
    float best_score = 0.0f;
    float runner_up = 0.0f;
    int best_digit = -1;
    for (int digit = 0; digit < 10; ++digit) {
        bool old_compatible = kTemplateHoles[static_cast<std::size_t>(digit)] == holes;
        if (old_compatible && centroid >= 0.0f) {
            const float template_centroid = kTemplateHoleCentroid[static_cast<std::size_t>(digit)];
            old_compatible = template_centroid >= 0.0f &&
                             std::abs(template_centroid - centroid) <= hole_centroid_tol;
        }
        const detail::CountSoftTemplate* soft = detail::find_count_soft_template(digit);
        // MuseScore 的粗衬线 2/5 实测内孔与旧/软模板先验不一致（2/5 这里都有 1 个
        // 内孔，旧先验 2/5 holes=0 → 只有 6 能参加比较，2→6、5→6）。soft 原型改为
        // 不靠孔洞门（score 本身还要过 digit_accept）；旧模板继续用孔洞先验。
        const bool soft_compatible = soft != nullptr;
        if (!old_compatible && !soft_compatible) {
            match.scores[static_cast<std::size_t>(digit)] = 0.0;
            continue;
        }
        float score = 0.0f;
        if (old_compatible) {
            const DigitTemplate& tmpl = old_set.digits[static_cast<std::size_t>(digit)];
            score = std::max({cosine(binary_canvas, tmpl.raw, tmpl.norm_raw),
                              cosine(binary_canvas, tmpl.dilate1, tmpl.norm_dilate1),
                              cosine(binary_canvas, tmpl.dilate2, tmpl.norm_dilate2)});
        }
        if (soft_compatible) {
            score = std::max(score, cosine(soft_canvas, soft->soft, soft->norm));
        }
        match.scores[static_cast<std::size_t>(digit)] = static_cast<double>(score);
        if (score > best_score) {
            runner_up = best_score;
            best_digit = digit;
            best_score = score;
        } else if (score > runner_up) {
            runner_up = score;
        }
    }
    match.digit = best_digit;
    match.score = static_cast<double>(best_score);
    match.margin = static_cast<double>(static_cast<float>(best_score - runner_up));
    match.accepted = best_digit >= 1 && best_score >= accept_min;
    return match;
}

const std::array<std::uint8_t, kDigitCanvasPixels>& digit_bitmap(int digit) {
    static const std::array<std::array<std::uint8_t, kDigitCanvasPixels>, 10> bitmaps = [] {
        std::array<std::array<std::uint8_t, kDigitCanvasPixels>, 10> built{};
        for (std::size_t index = 0; index < built.size(); ++index) {
            built[index] = decode_bits(text_digit_templates()[index]);
        }
        return built;
    }();
    return bitmaps[static_cast<std::size_t>(std::clamp(digit, 0, 9))];
}

} // namespace aiaomr::common::glyph_match
