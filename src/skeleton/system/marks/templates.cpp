#include "../common.hpp"

#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

// S3 印刷小号数字模板（旧 v0 的 16x24 二值掩码 + 归一化/余弦匹配）；拍号数字见 timesig_digits。
// 与谱带证据提取（common.cpp）分开：这里只依赖画布与模板，不依赖页面几何。

namespace aiaomr::skeleton::detail {
namespace {

constexpr int kGlyphCanvasWidth = GlyphCanvas::kWidth;
constexpr int kGlyphCanvasHeight = GlyphCanvas::kHeight;
// 旧 v0 tab/glyphs.py：归一化画布 16x24、高斯 sigma 0.8、bit 阈值 0.30。
constexpr double kTemplateBlurSigma = 0.8;

// 印刷小号数字模板数据来自 common/glyph_match/digit_templates.cpp（经 text_digit_templates()
// 暴露；16x24 二值掩码按行打包成 hex）。
// 拍号数字模板已迁到 system/timesig_digits（产品空间 BLSME 库，无旧模板 fallback）。
// 旧 v0 skeleton_const.py 的 TEXT_DIGIT_ACCEPT 改为 thresholds.marks.text_digit_accept（0.75）。

std::vector<uint8_t> component_bits(const InkBand& band, int x, int y, int width, int height) {
    std::vector<uint8_t> bits;
    if (width <= 0 || height <= 0) {
        return bits;
    }
    bits.reserve(static_cast<std::size_t>(width) * height);
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            bits.push_back(band.at(x + column, y + row));
        }
    }
    return bits;
}

GlyphCanvas canvas_from_mat(const cv::Mat& mat) {
    GlyphCanvas canvas;
    for (int row = 0; row < canvas.kHeight; ++row) {
        for (int column = 0; column < canvas.kWidth; ++column) {
            canvas.values[static_cast<std::size_t>(row) * canvas.kWidth + column] =
                mat.at<float>(row, column);
        }
    }
    return canvas;
}

} // namespace

GlyphCanvas decode_canvas(const common::GlyphTemplate& glyph) {
    GlyphCanvas canvas;
    const std::vector<float> decoded = common::decode_glyph_template(glyph);
    for (std::size_t index = 0; index < canvas.values.size() && index < decoded.size(); ++index) {
        canvas.values[index] = decoded[index];
    }
    return canvas;
}

GlyphCanvas normalize_mask(const std::vector<uint8_t>& bits, int width, int height) {
    GlyphCanvas canvas;
    if (width <= 0 || height <= 0 || bits.size() < static_cast<std::size_t>(width) * height) {
        return canvas;
    }
    cv::Mat mask(height, width, CV_32FC1);
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            mask.at<float>(row, column) =
                bits[static_cast<std::size_t>(row) * width + column] != 0 ? 1.0f : 0.0f;
        }
    }
    const double scale = std::min(static_cast<double>(kGlyphCanvasWidth) / width,
                                  static_cast<double>(kGlyphCanvasHeight) / height);
    const int new_width = std::max(1, static_cast<int>(std::lround(width * scale)));
    const int new_height = std::max(1, static_cast<int>(std::lround(height * scale)));
    cv::Mat resized;
    cv::resize(mask, resized, cv::Size(new_width, new_height), 0.0, 0.0, cv::INTER_AREA);
    cv::Mat full = cv::Mat::zeros(kGlyphCanvasHeight, kGlyphCanvasWidth, CV_32FC1);
    const int offset_x = (kGlyphCanvasWidth - new_width) / 2;
    const int offset_y = (kGlyphCanvasHeight - new_height) / 2;
    resized.copyTo(full(cv::Rect(offset_x, offset_y, new_width, new_height)));
    cv::Mat blurred;
    cv::GaussianBlur(full, blurred, cv::Size(0, 0), kTemplateBlurSigma);
    return canvas_from_mat(blurred);
}

GlyphCanvas normalize_component(const InkBand& band, const GlyphComponent& component) {
    return normalize_mask(
        component_bits(band, component.x, component.y, component.width, component.height),
        component.width, component.height);
}

const DigitTemplates& digit_templates() {
    static const DigitTemplates templates = [] {
        DigitTemplates built;
        for (std::size_t index = 0; index < built.text.size(); ++index) {
            built.text[index] = decode_canvas(common::glyph_match::text_digit_templates()[index]);
            built.text_norm[index] = glyph_squared_norm(built.text[index]);
        }
        return built;
    }();
    return templates;
}

std::pair<std::optional<int>, double> match_text_canvas(const GlyphCanvas& canvas,
                                                        const SkeletonThresholds& thresholds) {
    const DigitTemplates& templates = digit_templates();
    const double canvas_norm = glyph_squared_norm(canvas);
    double best = 0.0;
    int best_digit = 0;
    for (std::size_t index = 0; index < templates.text.size(); ++index) {
        const double score =
            glyph_cosine(canvas, canvas_norm, templates.text[index], templates.text_norm[index]);
        if (score > best) {
            best = score;
            best_digit = static_cast<int>(index);
        }
    }
    if (best >= thresholds.marks.text_digit_accept) {
        return {std::optional<int>(best_digit), best};
    }
    return {std::nullopt, best};
}

std::pair<std::optional<int>, double> match_text_digit(const InkBand& band,
                                                       const GlyphComponent& component,
                                                       const SkeletonThresholds& thresholds) {
    return match_text_canvas(normalize_component(band, component), thresholds);
}

} // namespace aiaomr::skeleton::detail
