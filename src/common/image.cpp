#include "aiaomr/common/api.hpp"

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

std::string rect_to_json_string(const Rect& rect) {
    return "[" + std::to_string(rect.x) + "," + std::to_string(rect.y) + "," +
           std::to_string(rect.x1()) + "," + std::to_string(rect.y1()) + "]";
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

Result<Image> decode_image(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(path)) {
        return make_error(ErrorCode::kInputError, "image not found: " + path.string());
    }
    cv::Mat bgr = cv::imread(path.string(), cv::IMREAD_COLOR);
    if (bgr.empty()) {
        return image_error("cannot decode image: " + path.string());
    }
    cv::Mat rgb;
    cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    if (!rgb.isContinuous()) {
        rgb = rgb.clone();
    }
    Image image;
    image.width = rgb.cols;
    image.height = rgb.rows;
    image.channels = rgb.channels();
    image.pixels.assign(rgb.data, rgb.data + rgb.total() * rgb.elemSize());
    return image;
}

Result<void> encode_png(const Image& image, const std::filesystem::path& path) {
    if (auto valid = validate_image(image); !valid) {
        return valid;
    }
    cv::Mat bgr;
    if (image.channels == 3) {
        cv::Mat rgb(image.height, image.width, CV_8UC3, const_cast<uint8_t*>(image.pixels.data()));
        cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
    } else {
        bgr = cv::Mat(image.height, image.width, CV_8UC1,
                      const_cast<uint8_t*>(image.pixels.data()))
                  .clone();
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    const std::vector<int> params{cv::IMWRITE_PNG_COMPRESSION, 6};
    if (!cv::imwrite(path.string(), bgr, params)) {
        return make_error(ErrorCode::kToolError, "cannot write png: " + path.string());
    }
    return Result<void>{};
}

Result<void> encode_jpeg(const Image& image, const std::filesystem::path& path, int quality) {
    if (auto valid = validate_image(image); !valid) {
        return valid;
    }
    cv::Mat bgr;
    if (image.channels == 3) {
        cv::Mat rgb(image.height, image.width, CV_8UC3, const_cast<uint8_t*>(image.pixels.data()));
        cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
    } else {
        bgr = cv::Mat(image.height, image.width, CV_8UC1,
                      const_cast<uint8_t*>(image.pixels.data()))
                  .clone();
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    const std::vector<int> params{cv::IMWRITE_JPEG_QUALITY, std::clamp(quality, 1, 100)};
    if (!cv::imwrite(path.string(), bgr, params)) {
        return make_error(ErrorCode::kToolError, "cannot write jpeg: " + path.string());
    }
    return Result<void>{};
}

}  // namespace aiaomr::common
