#include "../common.hpp"

#include "../printed/glyph_templates.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

// S3 数字模板（印刷小号数字 / 拍号数字）：旧 v0 的 16x24 二值掩码 + 归一化/余弦匹配。
// 与谱带证据提取（common.cpp）分开：这里只依赖画布与模板，不依赖页面几何。

namespace aiaomr::skeleton::detail {
namespace {

constexpr int kGlyphCanvasWidth = GlyphCanvas::kWidth;
constexpr int kGlyphCanvasHeight = GlyphCanvas::kHeight;
// 旧 v0 tab/glyphs.py：归一化画布 16x24、高斯 sigma 0.8、bit 阈值 0.30。
constexpr double kTemplateBlurSigma = 0.8;

// 印刷数字/拍号数字模板数据来自 printed/glyph_templates.hpp（16x24 二值掩码按行打包成 hex）。
// clang-format off
constexpr std::array<common::GlyphTemplate, 2> kBeatTypeDigits = {{
    {16, 24, 2, common::GlyphTemplateEncoding::kBinaryPacked,
     "00000000000038fcf87ffc7ffc3ffe3ffe7ffc7f7c7f00fe01f007c00f803fc37ffffffffffffffee3fc000000000000"},
    {16, 24, 4, common::GlyphTemplateEncoding::kBinaryPacked,
     "00000000000007e007e00fe00ff80ff81ff81ff81ff83cf879f8f9fcffffffffffff01f801f803fc07fe000000000000"},
}};
// 备选字体（MuseScore/GP8）拍号数字：从 archive gallery 真实导出页实测提取并平均归一化；
// 只收录有样本的位数（1/2/3/4/5/6/8），其余为空串，匹配时由主模板/文字数字兜底。
constexpr std::array<common::GlyphTemplate, 10> kBeatTypeAltDigits = {{
    {16, 24, 0, common::GlyphTemplateEncoding::kBinaryPacked,
     ""},
    {16, 24, 1, common::GlyphTemplateEncoding::kBinaryPacked,
     "0ffe0ffe0ffe1ffe1ffe3ffe3ffe3ffe7ffe73fc000000000000000003fc03fe03fe03fe03fe03fe03fe03fe07fe07fe"},
    {16, 24, 2, common::GlyphTemplateEncoding::kBinaryPacked,
     "000000000000707ef83ffc3ffe3ffe3ffe7ffc7f00000000000007000f803fe33fff7ffffffffffe0000000000000000"},
    {16, 24, 3, common::GlyphTemplateEncoding::kBinaryPacked,
     "0000000078fcfc7efc7ffe7ffe7ffe7f7c7e00fc00000000003c387ffc7ffc7ffe7ffe7ffe7ffcfffc7e000000000000"},
    {16, 24, 4, common::GlyphTemplateEncoding::kBinaryPacked,
     "000000000000000007e00fe00ff80ff81ff81ff80e7800000000f1f8fffffffffffe01f801f801fc0000000000000000"},
    {16, 24, 5, common::GlyphTemplateEncoding::kBinaryPacked,
     "00000000fffcfffcfff8fff0e000e180fff0fff8000000000000fc3ffe3ffe3ffe3ffe7ffe7ffcfff8fc000000000000"},
    {16, 24, 6, common::GlyphTemplateEncoding::kBinaryPacked,
     "0000000000001e7e3e7f7c7ffc7efc38fc00fce0000000000000fc3ffc3ffc3ffc3f7e3f3e7f1e7c0000000000000000"},
    {16, 24, 7, common::GlyphTemplateEncoding::kBinaryPacked,
     ""},
    {16, 24, 8, common::GlyphTemplateEncoding::kBinaryPacked,
     "000000000000780ef80ff80ffc0fff0ffffefffc000000000000f1fff0ffe03fe01fe01ff01ff03e0000000000000000"},
    {16, 24, 9, common::GlyphTemplateEncoding::kBinaryPacked,
     ""},
}};
// clang-format on
// 旧 v0 skeleton_const.py 的 TEXT_DIGIT_ACCEPT / TIMESIG_DIGIT_ACCEPT 改为
// thresholds.marks.text_digit_accept / beat_type_digit_accept（默认同旧值 0.75）。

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

// 模板 L2 范数：与旧 canvas_cosine 内 norm_b 的逐项 double 累加同序，预计算后逐位相同。
double template_norm(const GlyphCanvas& values) {
    double norm = 0.0;
    for (const float value : values.values) {
        norm += static_cast<double>(value) * value;
    }
    return norm;
}

// 已知模板范数的余弦：dot / values_norm 仍按原顺序累加，仅省去重复的模板范数计算。
double cosine_with_template_norm(const GlyphCanvas& values, const GlyphCanvas& tmpl,
                                 double tmpl_norm) {
    double dot = 0.0;
    double values_norm = 0.0;
    for (std::size_t index = 0; index < values.values.size(); ++index) {
        dot += static_cast<double>(values.values[index]) * tmpl.values[index];
        values_norm += static_cast<double>(values.values[index]) * values.values[index];
    }
    if (values_norm <= 0.0 || tmpl_norm <= 0.0) {
        return 0.0;
    }
    return dot / (std::sqrt(values_norm) * std::sqrt(tmpl_norm));
}

}  // namespace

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
    return normalize_mask(component_bits(band, component.x, component.y, component.width,
                                         component.height),
                          component.width, component.height);
}

const DigitTemplates& digit_templates() {
    static const DigitTemplates templates = [] {
        DigitTemplates built;
        for (std::size_t index = 0; index < built.text.size(); ++index) {
            built.text[index] = decode_canvas(kTextDigits[index]);
            built.text_norm[index] = template_norm(built.text[index]);
        }
        for (std::size_t index = 0; index < built.beat_type.size(); ++index) {
            built.beat_type[index] = decode_canvas(kBeatTypeDigits[index]);
            built.beat_type_norm[index] = template_norm(built.beat_type[index]);
        }
        for (std::size_t index = 0; index < built.beat_type_alt.size(); ++index) {
            if (!kBeatTypeAltDigits[index].hex.empty()) {
                built.beat_type_alt[index] = decode_canvas(kBeatTypeAltDigits[index]);
                built.beat_type_alt_valid[index] = 1;
                built.beat_type_alt_norm[index] = template_norm(built.beat_type_alt[index]);
            }
        }
        return built;
    }();
    return templates;
}

std::pair<std::optional<int>, double> match_text_canvas(
    const GlyphCanvas& canvas, const SkeletonThresholds& thresholds) {
    const DigitTemplates& templates = digit_templates();
    double best = 0.0;
    int best_digit = 0;
    for (std::size_t index = 0; index < templates.text.size(); ++index) {
        const double score =
            cosine_with_template_norm(canvas, templates.text[index], templates.text_norm[index]);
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

std::pair<std::optional<int>, double> match_beat_type_canvas(
    const GlyphCanvas& canvas, const SkeletonThresholds& thresholds) {
    const DigitTemplates& templates = digit_templates();
    // 主模板只覆盖 2/4（旧语料）；拍号可能含 0–9 任意数字（3/4、6/8、12/8…），
    // 再用 text 数字模板（0–9）与备选字体模板兜底，取三套里的最高分。
    const int labels[2] = {2, 4};
    double best = 0.0;
    int best_digit = 0;
    for (std::size_t index = 0; index < templates.beat_type.size(); ++index) {
        const double score = cosine_with_template_norm(canvas, templates.beat_type[index],
                                                       templates.beat_type_norm[index]);
        if (score > best) {
            best = score;
            best_digit = labels[index];
        }
    }
    for (std::size_t index = 0; index < templates.text.size(); ++index) {
        const double score =
            cosine_with_template_norm(canvas, templates.text[index], templates.text_norm[index]);
        if (score > best) {
            best = score;
            best_digit = static_cast<int>(index);
        }
    }
    for (std::size_t index = 0; index < templates.beat_type_alt.size(); ++index) {
        if (templates.beat_type_alt_valid[index] == 0) {
            continue;
        }
        const double score = cosine_with_template_norm(canvas, templates.beat_type_alt[index],
                                                       templates.beat_type_alt_norm[index]);
        if (score > best) {
            best = score;
            best_digit = static_cast<int>(index);
        }
    }
    if (best >= thresholds.marks.beat_type_digit_accept) {
        return {std::optional<int>(best_digit), best};
    }
    return {std::nullopt, best};
}

std::pair<std::optional<int>, double> match_text_digit(
    const InkBand& band, const GlyphComponent& component,
    const SkeletonThresholds& thresholds) {
    return match_text_canvas(normalize_component(band, component), thresholds);
}

}  // namespace aiaomr::skeleton::detail
