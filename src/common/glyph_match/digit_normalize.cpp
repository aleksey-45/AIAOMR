#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

// 印刷数字单字归一化（原 measure/tab/tab_glyphs.cpp 与 skeleton/system/printed/glyph.cpp
// 的归一化逻辑原样迁入）：
// - TAB 侧：mask 非 0 即墨 → 等比 area-average letterbox 到 16x24 → 居中 → 5 抽头高斯
//   （σ≈0.8，系数 1/16-4/16-6/16-4/16-1/16，边缘复制）；分类器再对画布做 L2。
// - skeleton 侧：binary 0/255 mask 经 cv::resize(INTER_AREA) + GaussianBlur(σ=0.8)；
//   soft 灰度先 1-gray/255 再等比 letterbox（不模糊，保留抗锯齿权重）。

namespace aiaomr::common::glyph_match {
namespace {

constexpr double kTemplateBlurSigma = 0.8; // 旧 tab/glyphs.py::_BLUR_SIGMA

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

} // namespace

std::vector<float> normalize_glyph_mask_5tap(const std::vector<std::uint8_t>& mask, int mask_width,
                                             int mask_height) {
    constexpr int canvas_width = kDigitCanvasWidth;
    constexpr int canvas_height = kDigitCanvasHeight;
    std::vector<float> canvas(
        static_cast<std::size_t>(canvas_width) * static_cast<std::size_t>(canvas_height), 0.0f);
    if (mask_width <= 0 || mask_height <= 0 ||
        mask.size() <
            static_cast<std::size_t>(mask_width) * static_cast<std::size_t>(mask_height)) {
        return canvas;
    }
    std::vector<float> source(mask.begin(),
                              mask.begin() + static_cast<std::ptrdiff_t>(mask_width) * mask_height);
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

DigitCanvas normalize_digit_mask_cv(BinaryImageView mask) {
    DigitCanvas out{};
    if (mask.empty() || mask.width <= 0 || mask.height <= 0) {
        return out;
    }
    const int stride = std::max(mask.width, mask.stride);
    cv::Mat source_view(mask.height, mask.width, CV_8U, const_cast<std::uint8_t*>(mask.data),
                        static_cast<std::size_t>(stride));
    cv::Mat source;
    source_view.convertTo(source, CV_32F, 1.0 / 255.0);
    const double scale = std::min(static_cast<double>(kDigitCanvasWidth) / source_view.cols,
                                  static_cast<double>(kDigitCanvasHeight) / source_view.rows);
    const int new_width = std::max(1, static_cast<int>(std::lround(source_view.cols * scale)));
    const int new_height = std::max(1, static_cast<int>(std::lround(source_view.rows * scale)));
    cv::Mat resized;
    cv::resize(source, resized, cv::Size(new_width, new_height), 0.0, 0.0, cv::INTER_AREA);
    cv::Mat canvas = cv::Mat::zeros(kDigitCanvasHeight, kDigitCanvasWidth, CV_32F);
    resized.copyTo(canvas(cv::Rect((kDigitCanvasWidth - new_width) / 2,
                                   (kDigitCanvasHeight - new_height) / 2, new_width, new_height)));
    cv::Mat blurred;
    cv::GaussianBlur(canvas, blurred, cv::Size(0, 0), kTemplateBlurSigma);
    for (int y = 0; y < kDigitCanvasHeight; ++y) {
        for (int x = 0; x < kDigitCanvasWidth; ++x) {
            out[static_cast<std::size_t>(y) * kDigitCanvasWidth + x] = blurred.at<float>(y, x);
        }
    }
    return out;
}

DigitCanvas normalize_digit_soft_cv(GrayImageView gray) {
    DigitCanvas out{};
    if (gray.empty() || gray.width <= 0 || gray.height <= 0) {
        return out;
    }
    const int stride = std::max(gray.width, gray.stride);
    cv::Mat source_view(gray.height, gray.width, CV_8U, const_cast<std::uint8_t*>(gray.data),
                        static_cast<std::size_t>(stride));
    cv::Mat source;
    source_view.convertTo(source, CV_32F, 1.0 / 255.0);
    cv::Mat ink = 1.0f - source;
    const double scale = std::min(static_cast<double>(kDigitCanvasWidth) / ink.cols,
                                  static_cast<double>(kDigitCanvasHeight) / ink.rows);
    const int new_width = std::max(1, static_cast<int>(std::lround(ink.cols * scale)));
    const int new_height = std::max(1, static_cast<int>(std::lround(ink.rows * scale)));
    cv::Mat resized;
    cv::resize(ink, resized, cv::Size(new_width, new_height), 0.0, 0.0, cv::INTER_AREA);
    cv::Mat canvas = cv::Mat::zeros(kDigitCanvasHeight, kDigitCanvasWidth, CV_32F);
    resized.copyTo(canvas(cv::Rect((kDigitCanvasWidth - new_width) / 2,
                                   (kDigitCanvasHeight - new_height) / 2, new_width, new_height)));
    for (int y = 0; y < kDigitCanvasHeight; ++y) {
        for (int x = 0; x < kDigitCanvasWidth; ++x) {
            out[static_cast<std::size_t>(y) * kDigitCanvasWidth + x] = canvas.at<float>(y, x);
        }
    }
    return out;
}

} // namespace aiaomr::common::glyph_match
