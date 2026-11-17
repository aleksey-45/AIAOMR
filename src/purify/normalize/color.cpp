#include "color.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"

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
    if (image.channels == 1) {
        out.pixels = image.pixels;
        return out;
    }
    cv::Mat rgb = wrap(image);
    cv::Mat gray;
    cv::cvtColor(rgb, gray, cv::COLOR_RGB2GRAY);
    out.pixels.assign(gray.data, gray.data + gray.total() * gray.elemSize());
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
    cv::Mat src(gray.height, gray.width, CV_8UC1, const_cast<uint8_t*>(gray.pixels.data()));
    cv::Mat binary;
    double threshold = cv::threshold(src, binary, 0, 255,
                                     cv::THRESH_BINARY | cv::THRESH_OTSU);
    const int value = static_cast<int>(std::lround(threshold));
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

}  // namespace aiaomr::purify::detail
