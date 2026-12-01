#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace aiaomr::common {
namespace {

Error image_error(std::string message) {
    return make_error(ErrorCode::kImageInvalid, std::move(message));
}

}  // namespace

Rect intersect(const Rect& a, const Rect& b) {
    const int x0 = std::max(a.x, b.x);
    const int y0 = std::max(a.y, b.y);
    const int x1 = std::min(a.x1(), b.x1());
    const int y1 = std::min(a.y1(), b.y1());
    if (x0 >= x1 || y0 >= y1) {
        return Rect{};
    }
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Rect unite(const Rect& a, const Rect& b) {
    if (a.empty()) {
        return b;
    }
    if (b.empty()) {
        return a;
    }
    const int x0 = std::min(a.x, b.x);
    const int y0 = std::min(a.y, b.y);
    const int x1 = std::max(a.x1(), b.x1());
    const int y1 = std::max(a.y1(), b.y1());
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Rect expand(const Rect& rect, int margin, int max_width, int max_height) {
    if (rect.empty()) {
        return rect;
    }
    const int x0 = std::max(0, rect.x - margin);
    const int y0 = std::max(0, rect.y - margin);
    const int x1 = std::min(max_width, rect.x1() + margin);
    const int y1 = std::min(max_height, rect.y1() + margin);
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Rect clamp(const Rect& rect, int max_width, int max_height) {
    const int x0 = std::clamp(rect.x, 0, max_width);
    const int y0 = std::clamp(rect.y, 0, max_height);
    const int x1 = std::clamp(rect.x1(), 0, max_width);
    const int y1 = std::clamp(rect.y1(), 0, max_height);
    if (x0 >= x1 || y0 >= y1) {
        return Rect{};
    }
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

Json rect_to_json(const Rect& rect) {
    return Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

Json rect_size_to_json(const Rect& rect) {
    return Json::array({rect.x, rect.y, rect.width, rect.height});
}

Result<void> validate_image(const Image& image) {
    if (image.width <= 0 || image.height <= 0) {
        return image_error("empty image");
    }
    if (image.channels != 1 && image.channels != 3) {
        return image_error("unsupported channel count: " + std::to_string(image.channels));
    }
    if (image.pixels.size() != image.byte_size()) {
        return image_error("pixel buffer size mismatch");
    }
    return Result<void>{};
}

Image crop_region(const Image& image, const Rect& rect) {
    Image out;
    if (image.empty()) {
        return out;
    }
    const int x0 = std::clamp(rect.x, 0, image.width);
    const int y0 = std::clamp(rect.y, 0, image.height);
    const int x1 = std::clamp(rect.x1(), 0, image.width);
    const int y1 = std::clamp(rect.y1(), 0, image.height);
    if (x1 <= x0 || y1 <= y0) {
        return out;
    }
    out.width = x1 - x0;
    out.height = y1 - y0;
    out.channels = image.channels;
    out.pixels.resize(out.byte_size());
    for (int y = 0; y < out.height; ++y) {
        const uint8_t* source = image.row(y0 + y) + static_cast<std::size_t>(x0) * image.channels;
        std::copy(source, source + out.stride(), out.row(y));
    }
    return out;
}

Result<Image> decode_image(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(path)) {
        return make_error(ErrorCode::kInputError, "image not found: " + path.string());
    }
    cv::Mat bgr = cv::imread(path.string(), cv::IMREAD_COLOR);
    if (bgr.empty()) {
        return image_error("cannot decode image: " + path.string());
    }
    Image image;
    image.width = bgr.cols;
    image.height = bgr.rows;
    image.channels = bgr.channels();
    // 直接把 RGB 转换写进 Image::pixels：避免 imread/cvtColor/assign 三份全尺寸拷贝。
    image.pixels.resize(static_cast<std::size_t>(image.width) *
                        static_cast<std::size_t>(image.height) *
                        static_cast<std::size_t>(image.channels));
    cv::Mat rgb(image.height, image.width, CV_8UC3, image.pixels.data());
    cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    return image;
}

Result<void> encode_png(const Image& image, const std::filesystem::path& path) {    if (auto valid = validate_image(image); !valid) {
        return valid;
    }
    cv::Mat bgr;
    if (image.channels == 3) {
        cv::Mat rgb(image.height, image.width, CV_8UC3, const_cast<uint8_t*>(image.pixels.data()));
        cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
    } else {
        bgr =
            cv::Mat(image.height, image.width, CV_8UC1, const_cast<uint8_t*>(image.pixels.data()));
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    // 压缩级别 3：审核图/裁片是给人看的产物，编码时间比体积更重要
    // （实测 4677x3307 单页 339 ms -> 223 ms，体积约 +50%）。
    const std::vector<int> params{cv::IMWRITE_PNG_COMPRESSION, 3};
    if (!cv::imwrite(path.string(), bgr, params)) {
        return make_error(ErrorCode::kToolError, "cannot write png: " + path.string());
    }
    return Result<void>{};
}

void gray_pixels(const Image& image, GrayMode mode, uint8_t* out) {
    if (out == nullptr || image.width <= 0 || image.height <= 0 || image.channels <= 0) {
        return;
    }
    const int channels = image.channels;
    if (mode == GrayMode::kLuma && channels >= 3) {
        cv::Mat rgb(image.height, image.width, CV_8UC3,
                    const_cast<uint8_t*>(image.pixels.data()));
        cv::Mat gray(image.height, image.width, CV_8UC1, out);
        cv::cvtColor(rgb, gray, cv::COLOR_RGB2GRAY);
        return;
    }
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* source = image.row(y);
        uint8_t* target = out + static_cast<std::size_t>(y) * image.width;
        for (int x = 0; x < image.width; ++x) {
            if (channels == 1) {
                target[x] = source[x];
                continue;
            }
            const uint8_t* pixel = source + static_cast<std::size_t>(x) * channels;
            if (mode == GrayMode::kAverage) {
                target[x] = static_cast<uint8_t>(
                    (static_cast<int>(pixel[0]) + pixel[1] + pixel[2]) / 3);
                continue;
            }
            // kInk：近中性色按亮度当灰；彩色 UI 叠色按亮/暗映射为纸/墨。
            const int luminance = (pixel[0] * 299 + pixel[1] * 587 + pixel[2] * 114) / 1000;
            const int max_channel = std::max(pixel[0], std::max(pixel[1], pixel[2]));
            const int min_channel = std::min(pixel[0], std::min(pixel[1], pixel[2]));
            if (max_channel - min_channel > 8) {
                target[x] = luminance >= 170 ? 255 : 0;
            } else {
                target[x] = static_cast<uint8_t>(luminance);
            }
        }
    }
}

}  // namespace aiaomr::common
