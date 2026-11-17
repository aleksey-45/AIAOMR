#pragma once

// 缩略图：只发降采样图给 VLM；长边 <= max_side_px、总像素 <= max_pixels、不放大。
// 固定 INTER_AREA + JPEG 质量，保证同一原图逐字节确定。

#include <cstdint>
#include <string>
#include <vector>

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition::internal {

inline constexpr std::string_view kThumbnailVersion = "thumbnail-v1";
inline constexpr int kLowResolutionPixels = 350000;  // 0.35 MP

struct Thumbnail {
    std::vector<uint8_t> jpeg;
    int width{0};
    int height{0};
    bool low_resolution{false};
};

Result<Thumbnail> downscale_to_jpeg(const common::Image& image, int max_side_px, int max_pixels,
                                    int min_side_px, int jpeg_quality);

// 缩略图版本串：编码参数变化必须导致缓存键变化。
std::string thumbnail_version(const RecognizeOptions& options);

}  // namespace aiaomr::recognition::internal
