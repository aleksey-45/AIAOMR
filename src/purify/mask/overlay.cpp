#include "overlay.hpp"

#include <algorithm>
#include <cstddef>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"

namespace aiaomr::purify::detail {

Mask make_mask(int width, int height) {
    Mask mask;
    if (width <= 0 || height <= 0) {
        return mask;
    }
    mask.width = width;
    mask.height = height;
    mask.bits.assign(static_cast<std::size_t>(width) * height, 0);
    return mask;
}

void fill_mask_rect(Mask& mask, const common::Rect& rect, uint8_t value) {
    if (mask.empty()) {
        return;
    }
    const common::Rect clipped =
        common::intersect(rect, common::Rect{0, 0, mask.width, mask.height});
    if (clipped.empty()) {
        return;
    }
    for (int y = clipped.y; y < clipped.y1(); ++y) {
        uint8_t* row = mask.bits.data() + mask.index(clipped.x, y);
        std::fill(row, row + clipped.width, value);
    }
}

Mask crop_mask(const Mask& mask, const common::Rect& rect) {
    if (mask.empty()) {
        return {};
    }
    const common::Rect clipped =
        common::intersect(rect, common::Rect{0, 0, mask.width, mask.height});
    if (clipped.empty()) {
        return {};
    }
    Mask out;
    out.width = clipped.width;
    out.height = clipped.height;
    out.bits.resize(static_cast<std::size_t>(clipped.width) * clipped.height);
    for (int y = 0; y < clipped.height; ++y) {
        const uint8_t* src = mask.bits.data() + mask.index(clipped.x, clipped.y + y);
        std::copy(src, src + clipped.width,
                  out.bits.data() + static_cast<std::size_t>(y) * out.width);
    }
    return out;
}

Mask resize_mask(const Mask& mask, int width, int height) {
    if (mask.empty() || width <= 0 || height <= 0) {
        return make_mask(std::max(0, width), std::max(0, height));
    }
    if (mask.width == width && mask.height == height) {
        return mask;
    }
    cv::Mat src(mask.height, mask.width, CV_8UC1, const_cast<uint8_t*>(mask.bits.data()));
    cv::Mat dst;
    cv::resize(src, dst, cv::Size(width, height), 0.0, 0.0, cv::INTER_NEAREST);
    Mask out;
    out.width = width;
    out.height = height;
    out.bits.assign(dst.data, dst.data + dst.total() * dst.elemSize());
    return out;
}

double mask_coverage(const Mask& mask) {
    if (mask.empty()) {
        return 0.0;
    }
    const std::size_t marked =
        static_cast<std::size_t>(std::count_if(mask.bits.begin(), mask.bits.end(),
                                               [](uint8_t value) { return value != 0; }));
    return static_cast<double>(marked) / static_cast<double>(mask.bits.size());
}

common::Rect mask_bbox(const Mask& mask) {
    if (mask.empty()) {
        return {};
    }
    int min_x = mask.width;
    int min_y = mask.height;
    int max_x = -1;
    int max_y = -1;
    for (int y = 0; y < mask.height; ++y) {
        const uint8_t* row = mask.bits.data() + mask.index(0, y);
        for (int x = 0; x < mask.width; ++x) {
            if (row[x] == 0) {
                continue;
            }
            min_x = std::min(min_x, x);
            min_y = std::min(min_y, y);
            max_x = std::max(max_x, x);
            max_y = std::max(max_y, y);
        }
    }
    if (max_x < 0) {
        return {};
    }
    return common::Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1};
}

std::vector<common::Rect> mask_regions(const Mask& mask, int min_area_px) {
    std::vector<common::Rect> regions;
    if (mask.empty()) {
        return regions;
    }
    cv::Mat src(mask.height, mask.width, CV_8UC1, const_cast<uint8_t*>(mask.bits.data()));
    cv::Mat binary;
    cv::compare(src, 0, binary, cv::CMP_NE);
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(binary, labels, stats, centroids);
    for (int label = 1; label < count; ++label) {
        const int area = stats.at<int>(label, cv::CC_STAT_AREA);
        if (area < std::max(1, min_area_px)) {
            continue;
        }
        const int left = stats.at<int>(label, cv::CC_STAT_LEFT);
        const int top = stats.at<int>(label, cv::CC_STAT_TOP);
        const int width = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int height = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        regions.push_back(common::Rect{left, top, width, height});
    }
    std::sort(regions.begin(), regions.end(), [](const common::Rect& a, const common::Rect& b) {
        if (a.y != b.y) {
            return a.y < b.y;
        }
        return a.x < b.x;
    });
    return regions;
}

}  // namespace aiaomr::purify::detail
