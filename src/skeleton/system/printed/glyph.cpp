#include "chain.hpp"

#include "../common.hpp"
#include "../../internal/image.hpp"

#include "glyph_templates.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::skeleton::detail::printed {

float l2_norm(const Canvas& values) {
    float sum = 0.0f;
    for (const float value : values) {
        sum += value * value;
    }
    return std::sqrt(sum);
}

namespace {

constexpr double kTemplateBlurSigma = 0.8; // 旧 tab/glyphs.py::_BLUR_SIGMA

// 旧模板 16x24 掩码按行打包的 hex（skeleton_const.py::_TEXT_DIGITS_HEX）。
Canvas dilate_once(const Canvas& values) {
    Canvas out{};
    for (int y = 0; y < kCanvasHeight; ++y) {
        for (int x = 0; x < kCanvasWidth; ++x) {
            float ink = 0.0f;
            for (int dy = -1; dy <= 1 && ink == 0.0f; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= kCanvasHeight) {
                    continue;
                }
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= kCanvasWidth) {
                        continue;
                    }
                    if (values[static_cast<std::size_t>(ny) * kCanvasWidth + nx] > 0.5f) {
                        ink = 1.0f;
                        break;
                    }
                }
            }
            out[static_cast<std::size_t>(y) * kCanvasWidth + x] = ink;
        }
    }
    return out;
}

std::array<uint8_t, kCanvasPixels> decode_bits(const common::GlyphTemplate& glyph) {
    std::array<uint8_t, kCanvasPixels> bits{};
    const std::vector<float> canvas = common::decode_glyph_template(glyph);
    for (std::size_t index = 0; index < bits.size(); ++index) {
        bits[index] = canvas[index] > 0.5f ? 1 : 0;
    }
    return bits;
}

} // namespace

const DigitSet& digit_templates() {
    static const DigitSet set = [] {
        DigitSet built;
        for (std::size_t digit = 0; digit < built.digits.size(); ++digit) {
            const auto bits = decode_bits(kTextDigits[digit]);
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

const std::array<uint8_t, kCanvasPixels>& digit_bitmap(int digit) {
    static const std::array<std::array<uint8_t, kCanvasPixels>, 10> bitmaps = [] {
        std::array<std::array<uint8_t, kCanvasPixels>, 10> built{};
        for (std::size_t index = 0; index < built.size(); ++index) {
            built[index] = decode_bits(kTextDigits[index]);
        }
        return built;
    }();
    return bitmaps[static_cast<std::size_t>(std::clamp(digit, 0, 9))];
}

// 等比 letterbox 到 16x24 + 高斯模糊（旧 tab/glyphs.py::normalize），输入 0/255 二值掩码。
Canvas normalize_glyph(const cv::Mat& mask) {
    Canvas out{};
    if (mask.empty()) {
        return out;
    }
    cv::Mat source;
    mask.convertTo(source, CV_32F, 1.0 / 255.0);
    const double scale = std::min(static_cast<double>(kCanvasWidth) / mask.cols,
                                  static_cast<double>(kCanvasHeight) / mask.rows);
    const int new_width = std::max(1, static_cast<int>(std::lround(mask.cols * scale)));
    const int new_height = std::max(1, static_cast<int>(std::lround(mask.rows * scale)));
    cv::Mat resized;
    cv::resize(source, resized, cv::Size(new_width, new_height), 0.0, 0.0, cv::INTER_AREA);
    cv::Mat canvas = cv::Mat::zeros(kCanvasHeight, kCanvasWidth, CV_32F);
    resized.copyTo(canvas(cv::Rect((kCanvasWidth - new_width) / 2, (kCanvasHeight - new_height) / 2,
                                   new_width, new_height)));
    cv::Mat blurred;
    cv::GaussianBlur(canvas, blurred, cv::Size(0, 0), kTemplateBlurSigma);
    for (int y = 0; y < kCanvasHeight; ++y) {
        for (int x = 0; x < kCanvasWidth; ++x) {
            out[static_cast<std::size_t>(y) * kCanvasWidth + x] = blurred.at<float>(y, x);
        }
    }
    return out;
}

// 等比 letterbox 到 16x24 的软灰度（0=纸、1=墨），不做二值/模糊，保留抗锯齿权重。
Canvas normalize_soft(const cv::Mat& gray_patch) {
    Canvas out{};
    if (gray_patch.empty()) {
        return out;
    }
    cv::Mat source;
    gray_patch.convertTo(source, CV_32F, 1.0 / 255.0);
    cv::Mat ink = 1.0f - source;
    const double scale = std::min(static_cast<double>(kCanvasWidth) / ink.cols,
                                  static_cast<double>(kCanvasHeight) / ink.rows);
    const int new_width = std::max(1, static_cast<int>(std::lround(ink.cols * scale)));
    const int new_height = std::max(1, static_cast<int>(std::lround(ink.rows * scale)));
    cv::Mat resized;
    cv::resize(ink, resized, cv::Size(new_width, new_height), 0.0, 0.0, cv::INTER_AREA);
    cv::Mat canvas = cv::Mat::zeros(kCanvasHeight, kCanvasWidth, CV_32F);
    resized.copyTo(canvas(cv::Rect((kCanvasWidth - new_width) / 2, (kCanvasHeight - new_height) / 2,
                                   new_width, new_height)));
    for (int y = 0; y < kCanvasHeight; ++y) {
        for (int x = 0; x < kCanvasWidth; ++x) {
            out[static_cast<std::size_t>(y) * kCanvasWidth + x] = canvas.at<float>(y, x);
        }
    }
    return out;
}

float cosine(const Canvas& values, const Canvas& tmpl, float tmpl_norm) {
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

// 在 [y0,y1) x [x0,x1) 内做墨迹 8 连通域；只清零纯谱线像素（line_ink_mask），保留字形笔画。
std::vector<Glyph> component_glyphs(const Gray& gray, double cut, int y0, int y1, int x0, int x1,
                                    const std::vector<float>& staff_lines) {
    std::vector<Glyph> glyphs;
    y0 = std::clamp(y0, 0, gray.height);
    y1 = std::clamp(y1, 0, gray.height);
    x0 = std::clamp(x0, 0, gray.width);
    x1 = std::clamp(x1, 0, gray.width);
    if (y1 - y0 < 2 || x1 - x0 < 2) {
        return glyphs;
    }
    cv::Mat mask(y1 - y0, x1 - x0, CV_8UC1);
    {
        const int cut_i = static_cast<int>(std::ceil(cut));
        const uint8_t* pixels = gray.pixels.data();
        for (int y = 0; y < mask.rows; ++y) {
            const uint8_t* source = pixels + static_cast<std::size_t>(y0 + y) * gray.width +
                                    static_cast<std::size_t>(x0);
            uchar* target = mask.ptr<uchar>(y);
            for (int x = 0; x < mask.cols; ++x) {
                target[x] = source[x] < cut_i ? 255 : 0;
            }
        }
    }
    {
        const LineInkMask line_mask = line_ink_mask(gray, cut, x0, y0, x1, y1, staff_lines);
        for (int y = 0; y < mask.rows; ++y) {
            uchar* target = mask.ptr<uchar>(y);
            const uint8_t* erased =
                line_mask.erased.data() + static_cast<std::size_t>(y) * line_mask.width;
            for (int x = 0; x < mask.cols; ++x) {
                if (erased[x] != 0) {
                    target[x] = 0;
                }
            }
        }
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8, CV_32S);
    for (int index = 1; index < count; ++index) {
        const int x = stats.at<int>(index, cv::CC_STAT_LEFT);
        const int y = stats.at<int>(index, cv::CC_STAT_TOP);
        const int width = stats.at<int>(index, cv::CC_STAT_WIDTH);
        const int height = stats.at<int>(index, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(index, cv::CC_STAT_AREA);
        if (width < 1 || height < 2 || area < 2) {
            continue;
        }
        Glyph glyph;
        glyph.rect = common::Rect{x + x0, y + y0, width, height};
        glyph.mask = cv::Mat::zeros(height, width, CV_8UC1);
        glyph.gray = cv::Mat::zeros(height, width, CV_8UC1);
        for (int py = 0; py < height; ++py) {
            for (int px = 0; px < width; ++px) {
                if (labels.at<int>(y + py, x + px) == index) {
                    glyph.mask.at<uchar>(py, px) = 255;
                }
                glyph.gray.at<uchar>(py, px) = gray.at(x0 + x + px, y0 + y + py);
            }
        }
        glyphs.push_back(std::move(glyph));
    }
    std::sort(glyphs.begin(), glyphs.end(),
              [](const Glyph& first, const Glyph& second) { return first.rect.x < second.rect.x; });
    return glyphs;
}

} // namespace aiaomr::skeleton::detail::printed
