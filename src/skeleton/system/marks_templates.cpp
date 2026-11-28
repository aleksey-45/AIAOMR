#include "marks_common.hpp"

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
// 与谱带证据提取（marks_common.cpp）分开：这里只依赖画布与模板，不依赖页面几何。

namespace aiaomr::skeleton::detail {
namespace {

constexpr int kGlyphCanvasWidth = GlyphCanvas::kWidth;
constexpr int kGlyphCanvasHeight = GlyphCanvas::kHeight;
// 旧 v0 tab/glyphs.py：归一化画布 16x24、高斯 sigma 0.8、bit 阈值 0.30。
constexpr double kTemplateBlurSigma = 0.8;
constexpr double kTemplateBitThreshold = 0.30;

// 印刷数字/拍号数字模板数据来自旧 v0 skeleton_const.py 的 _TEXT_DIGITS_HEX /
// _TIMESIG_DIGITS_HEX（16x24 二值掩码按行打包成 hex），此处按行解码复用。
constexpr std::array<std::string_view, 10> kTextDigitHex = {
    "0ff01ff83e7c3c3c781ef81ff81ff81ff80ff00ff00ff00ff00ff00ff00ff01ff81ff81ff81f781e3c3c3e7c1ff80ff0",
    "07800f801f8007800780038003800380038003800380038003800380038003800380038003800380038007c007c00fe0",
    "1ff01ff83ffc7cfef07ee03e001e001e001e001c003c00380038007000e000c00180030006000c011c077fffffffffff",
    "0ff01ff83ff8707c603c003c003c00380078007001f003fc03fc00fe003f001f001f000f000e001e001cfc38fff0ffe0",
    "007c007c00fc00fc01fc03fc03fc077c0e7c1c7c1c7c387c707cf07cffffffffffff007c007c007c007c007c00380038",
    "07fe07fe0ffc0e001c003c003f007fc03ff00ff801fc007c003e001e001f001f000e000e001c003cf078fff0ffe0ffc0",
    "00fc01f003c00f801f001e003c003c007de0fff8fffcf83ef03ff01ff01ff01ff00ff00ff81ff81e781c3c381e701ff0",
    "7fff7ffffffef03cc01c801c00380038003800700070007000f000e000e001c001c001c003c003800380078007000700",
    "1ff03c78783cf01ef01ef01ef81cfc3c7e783ff01fe00fe00ff03ff878fcf87ef03ef01ff01ff00ff01e781c3c381ff0",
    "1ff01ff03c78f83cf03cf03ef01ff01ff01ff01ff81ffc3f3ffe1ffe077c007c007800f001f003e007801f007e00",
};
constexpr std::array<std::string_view, 2> kBeatTypeDigitHex = {
    "00000000000038fcf87ffc7ffc3ffe3ffe7ffc7f7c7f00fe01f007c00f803fc37ffffffffffffffee3fc000000000000",
    "00000000000007e007e00fe00ff80ff81ff81ff81ff83cf879f8f9fcffffffffffff01f801f803fc07fe000000000000",
};
// 备选字体（MuseScore/GP8）拍号数字：从 archive gallery 真实导出页实测提取并平均归一化；
// 只收录有样本的位数（1/2/3/4/5/6/8），其余为空串，匹配时由主模板/文字数字兜底。
constexpr std::array<std::string_view, 10> kBeatTypeAltDigitHex = {
    "",
    "0ffe0ffe0ffe1ffe1ffe3ffe3ffe3ffe7ffe73fc000000000000000003fc03fe03fe03fe03fe03fe03fe03fe07fe07fe",
    "000000000000707ef83ffc3ffe3ffe3ffe7ffc7f00000000000007000f803fe33fff7ffffffffffe0000000000000000",
    "0000000078fcfc7efc7ffe7ffe7ffe7f7c7e00fc00000000003c387ffc7ffc7ffe7ffe7ffe7ffcfffc7e000000000000",
    "000000000000000007e00fe00ff80ff81ff81ff80e7800000000f1f8fffffffffffe01f801f801fc0000000000000000",
    "00000000fffcfffcfff8fff0e000e180fff0fff8000000000000fc3ffe3ffe3ffe3ffe7ffe7ffcfff8fc000000000000",
    "0000000000001e7e3e7f7c7ffc7efc38fc00fce0000000000000fc3ffc3ffc3ffc3f7e3f3e7f1e7c0000000000000000",
    "",
    "000000000000780ef80ff80ffc0fff0ffffefffc000000000000f1fff0ffe03fe01fe01ff01ff03e0000000000000000",
    "",
};
// 旧 v0 skeleton_const.py 的 TEXT_DIGIT_ACCEPT / TIMESIG_DIGIT_ACCEPT 改为
// thresholds.marks.text_digit_accept / beat_type_digit_accept（默认同旧值 0.75）。

uint8_t hex_value(char character) {
    if (character >= '0' && character <= '9') {
        return static_cast<uint8_t>(character - '0');
    }
    if (character >= 'a' && character <= 'f') {
        return static_cast<uint8_t>(character - 'a' + 10);
    }
    if (character >= 'A' && character <= 'F') {
        return static_cast<uint8_t>(character - 'A' + 10);
    }
    return 0;
}

std::vector<uint8_t> decode_hex_bytes(std::string_view hex) {
    std::vector<uint8_t> bytes;
    bytes.reserve(hex.size() / 2);
    for (std::size_t index = 0; index + 1 < hex.size(); index += 2) {
        bytes.push_back(static_cast<uint8_t>((hex_value(hex[index]) << 4) |
                                             hex_value(hex[index + 1])));
    }
    return bytes;
}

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

}  // namespace

GlyphCanvas decode_canvas(std::string_view hex) {
    GlyphCanvas canvas;
    const std::vector<uint8_t> bytes = decode_hex_bytes(hex);
    const std::size_t total = static_cast<std::size_t>(canvas.kWidth) * canvas.kHeight;
    for (std::size_t index = 0; index < total; ++index) {
        const std::size_t byte_index = index / 8;
        if (byte_index >= bytes.size()) {
            break;
        }
        const int bit = (bytes[byte_index] >> (7 - static_cast<int>(index % 8))) & 1;
        canvas.values[index] =
            static_cast<float>(bit) > kTemplateBitThreshold ? 1.0f : 0.0f;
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

double canvas_cosine(const GlyphCanvas& a, const GlyphCanvas& b) {
    double dot = 0.0;
    double norm_a = 0.0;
    double norm_b = 0.0;
    for (std::size_t index = 0; index < a.values.size(); ++index) {
        dot += static_cast<double>(a.values[index]) * b.values[index];
        norm_a += static_cast<double>(a.values[index]) * a.values[index];
        norm_b += static_cast<double>(b.values[index]) * b.values[index];
    }
    const double denominator = std::sqrt(norm_a) * std::sqrt(norm_b);
    if (!(denominator > 0.0)) {
        return 0.0;
    }
    return dot / denominator;
}

const DigitTemplates& digit_templates() {
    static const DigitTemplates templates = [] {
        DigitTemplates built;
        for (std::size_t index = 0; index < built.text.size(); ++index) {
            built.text[index] = decode_canvas(kTextDigitHex[index]);
        }
        for (std::size_t index = 0; index < built.beat_type.size(); ++index) {
            built.beat_type[index] = decode_canvas(kBeatTypeDigitHex[index]);
        }
        for (std::size_t index = 0; index < built.beat_type_alt.size(); ++index) {
            if (!kBeatTypeAltDigitHex[index].empty()) {
                built.beat_type_alt[index] = decode_canvas(kBeatTypeAltDigitHex[index]);
                built.beat_type_alt_valid[index] = 1;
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
        const double score = canvas_cosine(canvas, templates.text[index]);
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
        const double score = canvas_cosine(canvas, templates.beat_type[index]);
        if (score > best) {
            best = score;
            best_digit = labels[index];
        }
    }
    for (std::size_t index = 0; index < templates.text.size(); ++index) {
        const double score = canvas_cosine(canvas, templates.text[index]);
        if (score > best) {
            best = score;
            best_digit = static_cast<int>(index);
        }
    }
    for (std::size_t index = 0; index < templates.beat_type_alt.size(); ++index) {
        if (templates.beat_type_alt_valid[index] == 0) {
            continue;
        }
        const double score = canvas_cosine(canvas, templates.beat_type_alt[index]);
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
