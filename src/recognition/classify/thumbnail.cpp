#include "thumbnail.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/common/api.hpp"

namespace aiaomr::recognition::internal {
namespace {

using common::ErrorCode;
using common::make_error;

}  // namespace

std::string thumbnail_version(const RecognizeOptions& options) {
    return std::string(kThumbnailVersion) + ":max_side=" + std::to_string(options.max_side_px) +
           ":max_pixels=" + std::to_string(options.max_pixels) +
           ":jpeg_quality=" + std::to_string(options.jpeg_quality);
}

Result<Thumbnail> downscale_to_jpeg(const common::Image& image, int max_side_px, int max_pixels,
                                    int min_side_px, int jpeg_quality) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    cv::Mat source;
    if (image.channels == 3) {
        cv::Mat rgb(image.height, image.width, CV_8UC3,
                    const_cast<uint8_t*>(image.pixels.data()));
        cv::cvtColor(rgb, source, cv::COLOR_RGB2BGR);
    } else {
        cv::Mat gray(image.height, image.width, CV_8UC1,
                     const_cast<uint8_t*>(image.pixels.data()));
        cv::cvtColor(gray, source, cv::COLOR_GRAY2BGR);
    }

    const double width = static_cast<double>(image.width);
    const double height = static_cast<double>(image.height);
    double scale = 1.0;
    if (max_side_px > 0) {
        const double longest = std::max(width, height);
        if (longest > static_cast<double>(max_side_px)) {
            scale = std::min(scale, static_cast<double>(max_side_px) / longest);
        }
    }
    if (max_pixels > 0) {
        const double area = width * height;
        if (area > static_cast<double>(max_pixels)) {
            scale = std::min(scale, std::sqrt(static_cast<double>(max_pixels) / area));
        }
    }

    cv::Mat output;
    if (scale >= 1.0) {
        output = source;
    } else {
        int target_width = std::max(1, static_cast<int>(std::floor(width * scale)));
        int target_height = std::max(1, static_cast<int>(std::floor(height * scale)));
        // 浮点 floor 后仍可能因取整略超预算，逐像素收回。
        while (max_pixels > 0 && target_width * target_height > max_pixels) {
            if (target_width >= target_height && target_width > 1) {
                --target_width;
            } else if (target_height > 1) {
                --target_height;
            } else {
                break;
            }
        }
        if (max_side_px > 0) {
            while (std::max(target_width, target_height) > max_side_px) {
                if (target_width >= target_height && target_width > 1) {
                    --target_width;
                } else if (target_height > 1) {
                    --target_height;
                } else {
                    break;
                }
            }
        }
        cv::resize(source, output, cv::Size(target_width, target_height), 0.0, 0.0,
                   cv::INTER_AREA);
    }

    std::vector<uint8_t> jpeg;
    const std::vector<int> params{cv::IMWRITE_JPEG_QUALITY, std::clamp(jpeg_quality, 1, 100)};
    if (!cv::imencode(".jpg", output, jpeg, params)) {
        return make_error(ErrorCode::kProcessingError, "cannot encode thumbnail jpeg");
    }
    if (jpeg.empty()) {
        return make_error(ErrorCode::kProcessingError, "thumbnail jpeg is empty");
    }

    Thumbnail thumbnail;
    thumbnail.jpeg = std::move(jpeg);
    thumbnail.width = output.cols;
    thumbnail.height = output.rows;
    thumbnail.low_resolution =
        std::max(image.width, image.height) < std::max(1, min_side_px) ||
        image.width * image.height < kLowResolutionPixels;
    return thumbnail;
}

}  // namespace aiaomr::recognition::internal
