#include "color.hpp"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>

#include <emmintrin.h>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../internal/image_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

cv::Mat wrap(const common::Image& image) {
    // OpenCV 只读视图；调用方不改写。
    const int type = image.channels == 3 ? CV_8UC3 : CV_8UC1;
    return cv::Mat(image.height, image.width, type, const_cast<uint8_t*>(image.pixels.data()));
}

common::Image from_rgb_mat(const cv::Mat& mat) {
    common::Image image;
    image.width = mat.cols;
    image.height = mat.rows;
    image.channels = 3;
    image.pixels.assign(mat.data, mat.data + mat.total() * mat.elemSize());
    return image;
}

common::Image from_gray_mat(const cv::Mat& mat) {
    common::Image image;
    image.width = mat.cols;
    image.height = mat.rows;
    image.channels = 1;
    image.pixels.assign(mat.data, mat.data + mat.total() * mat.elemSize());
    return image;
}

cv::Mat resized(const cv::Mat& src, int width, int height) {
    const bool shrink = width <= src.cols && height <= src.rows;
    cv::Mat out;
    cv::resize(src, out, cv::Size(width, height), 0.0, 0.0,
               shrink ? cv::INTER_AREA : cv::INTER_LINEAR);
    return out;
}

}  // namespace

Result<common::Image> normalize_color(const common::Image& image) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    if (image.channels == 3) {
        common::Image rgb;
        rgb.width = image.width;
        rgb.height = image.height;
        rgb.channels = 3;
        rgb.pixels = image.pixels;
        return rgb;
    }
    cv::Mat gray = wrap(image);
    cv::Mat rgb;
    cv::cvtColor(gray, rgb, cv::COLOR_GRAY2RGB);
    return from_rgb_mat(rgb);
}

common::Image to_rgb(const common::Image& image) {
    // 内部调用都基于已校验的图；这里不再重复校验，只做通道统一。
    if (image.channels == 3) {
        common::Image rgb;
        rgb.width = image.width;
        rgb.height = image.height;
        rgb.channels = 3;
        rgb.pixels = image.pixels;
        return rgb;
    }
    cv::Mat gray = wrap(image);
    cv::Mat rgb;
    cv::cvtColor(gray, rgb, cv::COLOR_GRAY2RGB);
    return from_rgb_mat(rgb);
}

GrayImage to_gray(const common::Image& image) {
    GrayImage out;
    out.width = image.width;
    out.height = image.height;
    out.pixels.resize(static_cast<std::size_t>(image.width) * image.height);
    common::gray_pixels(image, out.pixels.data());
    return out;
}

common::Image resize_rgb(const common::Image& image, int width, int height) {
    if (image.channels == 3) {
        cv::Mat src = wrap(image);
        return from_rgb_mat(resized(src, width, height));
    }
    cv::Mat src = wrap(image);
    cv::Mat gray = resized(src, width, height);
    return from_gray_mat(gray);
}

common::Image downscale_rgb(const common::Image& image, int max_side_px) {
    const int side = effective_max_side(max_side_px);
    const int longest = std::max(image.width, image.height);
    if (longest <= side) {
        return to_rgb(image);
    }
    const double scale = static_cast<double>(side) / static_cast<double>(longest);
    const int width = std::max(1, static_cast<int>(std::lround(image.width * scale)));
    const int height = std::max(1, static_cast<int>(std::lround(image.height * scale)));
    return resize_rgb(image, width, height);
}

GrayImage downscale_gray(const GrayImage& gray, int max_side_px) {
    const int side = effective_max_side(max_side_px);
    const int longest = std::max(gray.width, gray.height);
    if (longest <= side || gray.empty()) {
        return gray;
    }
    const double scale = static_cast<double>(side) / static_cast<double>(longest);
    const int width = std::max(1, static_cast<int>(std::lround(gray.width * scale)));
    const int height = std::max(1, static_cast<int>(std::lround(gray.height * scale)));
    cv::Mat src(gray.height, gray.width, CV_8UC1, const_cast<uint8_t*>(gray.pixels.data()));
    cv::Mat dst;
    cv::resize(src, dst, cv::Size(width, height), 0.0, 0.0, cv::INTER_AREA);
    GrayImage out;
    out.width = width;
    out.height = height;
    out.pixels.assign(dst.data, dst.data + dst.total() * dst.elemSize());
    return out;
}

GrayImage resize_gray_to_width(const GrayImage& gray, int width) {
    if (gray.empty() || width <= 0 || gray.width == width) {
        return gray;
    }
    const int height =
        std::max(1, static_cast<int>(std::lround(gray.height * (static_cast<double>(width) /
                                                                gray.width))));
    cv::Mat src(gray.height, gray.width, CV_8UC1, const_cast<uint8_t*>(gray.pixels.data()));
    cv::Mat dst = resized(src, width, height);
    if (dst.type() != CV_8UC1) {
        cv::Mat gray_dst;
        cv::cvtColor(dst, gray_dst, cv::COLOR_RGB2GRAY);
        dst = gray_dst;
    }
    GrayImage out;
    out.width = dst.cols;
    out.height = dst.rows;
    out.pixels.assign(dst.data, dst.data + dst.total() * dst.elemSize());
    return out;
}

int otsu_threshold(const GrayImage& gray) {
    if (gray.empty()) {
        return 0;
    }
    // 与 cv::threshold(THRESH_BINARY | THRESH_OTSU) 同一判据：这里只需要阈值，不再写
    // 1 B/px 的二值图（省一整遍扫描与分配）。Otsu 只依赖 256 档直方图，逐位复刻 OpenCV
    // getThreshVal_Otsu_8u 的通用路径（同顺序 double 累计与 max_sigma 取等规则）。
    int h0[256] = {};
    int h1[256] = {};
    int h2[256] = {};
    int h3[256] = {};
    const int width = gray.width;
    const int height = gray.height;
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = gray.pixels.data() + gray.index(0, y);
        int x = 0;
        for (; x <= width - 4; x += 4) {
            ++h0[row[x]];
            ++h1[row[x + 1]];
            ++h2[row[x + 2]];
            ++h3[row[x + 3]];
        }
        for (; x < width; ++x) {
            ++h0[row[x]];
        }
    }
    const double scale = 1.0 / static_cast<double>(width * height);
    double mu = 0.0;
    for (int level = 0; level < 256; ++level) {
        mu += level * static_cast<double>(h0[level] + h1[level] + h2[level] + h3[level]);
    }
    mu *= scale;
    double mu1 = 0.0;
    double q1 = 0.0;
    double max_sigma = 0.0;
    double max_val = 0.0;
    for (int level = 0; level < 256; ++level) {
        const double p_i = (h0[level] + h1[level] + h2[level] + h3[level]) * scale;
        mu1 *= q1;
        q1 += p_i;
        const double q2 = 1.0 - q1;
        if (std::min(q1, q2) < FLT_EPSILON || std::max(q1, q2) > 1.0 - FLT_EPSILON) {
            continue;
        }
        mu1 = (mu1 + level * p_i) / q1;
        const double mu2 = (mu - q1 * mu1) / q2;
        const double sigma = q1 * q2 * (mu1 - mu2) * (mu1 - mu2);
        if (sigma > max_sigma) {
            max_sigma = sigma;
            max_val = level;
        }
    }
    const int value = static_cast<int>(std::lround(max_val));
    // 单色图 Otsu 无定义（返回 0 或 255）：按“无墨迹”处理，避免把整幅当墨。
    if (value <= 0) {
        return 0;
    }
    // Otsu 的约定是“gray > threshold 为前景”；+1 后统一成“gray < threshold 为墨”，
    // 避免三色合成图（黑边/墨迹/白纸）里阈值落在间隙下端、把墨迹漏掉。
    if (value >= 255) {
        return 255;
    }
    return value + 1;
}

// 就地 3x3 中值去噪；3 通道/灰度都支持，边界复制。
void median_denoise(common::Image& image) {
    if (image.empty() || (image.channels != 1 && image.channels != 3)) {
        return;
    }
    cv::Mat src(image.height, image.width, image.channels == 3 ? CV_8UC3 : CV_8UC1,
                image.pixels.data());
    cv::Mat dst;
    cv::medianBlur(src, dst, 3);
    // 边界复制，像素顺序与输入一致；medianBlur 输出连续。
    std::copy(dst.data, dst.data + dst.total() * dst.elemSize(), image.pixels.begin());
}

common::Rect scale_rect(const common::Rect& rect, double scale_x, double scale_y, int max_width,
                        int max_height) {
    if (rect.empty() || scale_x <= 0.0 || scale_y <= 0.0) {
        return {};
    }
    const int x0 = std::clamp(static_cast<int>(std::floor(rect.x * scale_x)), 0, max_width);
    const int y0 = std::clamp(static_cast<int>(std::floor(rect.y * scale_y)), 0, max_height);
    const int x1 =
        std::clamp(static_cast<int>(std::ceil(rect.x1() * scale_x)), 0, max_width);
    const int y1 =
        std::clamp(static_cast<int>(std::ceil(rect.y1() * scale_y)), 0, max_height);
    if (x0 >= x1 || y0 >= y1) {
        return {};
    }
    return common::Rect{x0, y0, x1 - x0, y1 - y0};
}

int effective_max_side(int max_side_px) {
    if (max_side_px <= 0) {
        return 4096;
    }
    return std::clamp(max_side_px, 16, 20000);
}

int effective_max_pages(int max_pages) {
    if (max_pages <= 0) {
        return 64;
    }
    return std::clamp(max_pages, 1, 4096);
}

double effective_min_overlap(double min_overlap) {
    if (!(min_overlap > 0.0)) {
        return 0.05;
    }
    return std::clamp(min_overlap, 0.0, 0.49);
}

double effective_content_margin(double content_margin) {
    if (!(content_margin >= 0.0)) {
        return 0.01;
    }
    return std::clamp(content_margin, 0.0, 0.2);
}

common::Image crop_image(const common::Image& image, const common::Rect& rect) {
    const common::Rect clipped =
        common::intersect(rect, common::Rect{0, 0, image.width, image.height});
    if (clipped.empty()) {
        return {};
    }
    common::Image out;
    out.width = clipped.width;
    out.height = clipped.height;
    out.channels = image.channels;
    out.pixels.resize(static_cast<std::size_t>(clipped.width) * clipped.height * image.channels);
    const std::size_t row_bytes = static_cast<std::size_t>(clipped.width) * image.channels;
    for (int y = 0; y < clipped.height; ++y) {
        const uint8_t* src = image.row(clipped.y + y) +
                             static_cast<std::size_t>(clipped.x) * image.channels;
        std::copy(src, src + row_bytes,
                  out.pixels.data() + static_cast<std::size_t>(y) * row_bytes);
    }
    return out;
}

InkCounts count_ink(const GrayImage& gray, int threshold, const common::Rect& roi) {
    InkCounts counts;
    const common::Rect clipped =
        common::intersect(roi, common::Rect{0, 0, gray.width, gray.height});
    if (clipped.empty() || gray.empty()) {
        return counts;
    }
    counts.rows.assign(static_cast<std::size_t>(clipped.height), 0);
    counts.cols.assign(static_cast<std::size_t>(clipped.width), 0);
    for (int y = 0; y < clipped.height; ++y) {
        const uint8_t* row = gray.pixels.data() + gray.index(clipped.x, clipped.y + y);
        int row_count = 0;
        for (int x = 0; x < clipped.width; ++x) {
            if (row[x] < threshold) {
                ++row_count;
                ++counts.cols[static_cast<std::size_t>(x)];
            }
        }
        counts.rows[static_cast<std::size_t>(y)] = row_count;
    }
    return counts;
}

std::vector<int> count_dark_rows(const common::Image& image, const GrayImage& gray, int threshold) {
    const int width = gray.width;
    const int height = gray.height;
    std::vector<int> counts(static_cast<std::size_t>(std::max(0, height)), 0);
    if (width <= 0 || height <= 0) {
        return counts;
    }
    if (threshold <= 0) {
        return counts;
    }
    if (threshold > 255) {
        std::fill(counts.begin(), counts.end(), width);
        return counts;
    }
    const int channels = image.channels;
    const bool check_equal = channels > 1;
    // 行暗像素计数是纯字节比较：SSE2 每 16 像素算一次 `gray < threshold` 并累加；
    // gray == threshold 的边界像素极稀疏，用 movemask 取出后按 luma_rgb 逐个复核。
    const __m128i zero = _mm_setzero_si128();
    const __m128i one = _mm_set1_epi8(1);
    const __m128i less_limit = _mm_set1_epi8(static_cast<char>(threshold - 1));
    const __m128i equal_value = _mm_set1_epi8(static_cast<char>(threshold));
    for (int y = 0; y < height; ++y) {
        const uint8_t* gray_row = gray.pixels.data() + gray.index(0, y);
        const uint8_t* data = check_equal ? image.row(y) : nullptr;
        __m128i sums = zero;
        int dark = 0;
        int x = 0;
        for (; x + 16 <= width; x += 16) {
            const __m128i values = _mm_loadu_si128(reinterpret_cast<const __m128i*>(gray_row + x));
            const __m128i less = _mm_cmpeq_epi8(_mm_min_epu8(values, less_limit), values);
            sums = _mm_add_epi64(sums, _mm_sad_epu8(_mm_and_si128(less, one), zero));
            if (check_equal) {
                unsigned equal =
                    static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(values, equal_value)));
                while (equal != 0) {
                    const int offset = static_cast<int>(std::countr_zero(equal));
                    equal &= equal - 1;
                    const uint8_t* pixel = data + static_cast<std::size_t>(x + offset) * channels;
                    dark += static_cast<int>(common::luma_rgb(pixel, channels) < threshold);
                }
            }
        }
        dark +=
            static_cast<int>(_mm_cvtsi128_si64(sums) + _mm_cvtsi128_si64(_mm_srli_si128(sums, 8)));
        for (; x < width; ++x) {
            const int value = gray_row[x];
            if (value < threshold) {
                ++dark;
            } else if (check_equal && value == threshold) {
                const uint8_t* pixel = data + static_cast<std::size_t>(x) * channels;
                dark += static_cast<int>(common::luma_rgb(pixel, channels) < threshold);
            }
        }
        counts[static_cast<std::size_t>(y)] = dark;
    }
    return counts;
}

}  // namespace aiaomr::purify::detail
