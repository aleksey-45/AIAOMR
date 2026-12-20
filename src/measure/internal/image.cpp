#include "image.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

namespace aiaomr::measure::detail {

cv::Mat to_gray(const common::Image& image) {
    cv::Mat canvas(image.height, image.width, CV_8UC1);
    common::gray_pixels(image, canvas.ptr<uint8_t>());
    return canvas;
}

int otsu_threshold(const cv::Mat& gray) {
    if (gray.empty()) {
        return 0;
    }
    cv::Mat scratch;
    return static_cast<int>(
        std::lround(cv::threshold(gray, scratch, 0, 255, cv::THRESH_BINARY_INV | cv::THRESH_OTSU)));
}

cv::Mat ink_mask(const cv::Mat& gray, int threshold) {
    cv::Mat binary;
    if (gray.empty()) {
        return binary;
    }
    cv::threshold(gray, binary, threshold, 255, cv::THRESH_BINARY_INV);
    return binary;
}

namespace {

cv::Mat hysteresis_ink(const cv::Mat& gray, int otsu, double weak_ratio) {
    cv::Mat binary = cv::Mat::zeros(gray.size(), CV_8UC1);
    if (gray.empty() || otsu <= 0) {
        return binary;
    }
    const int strong_threshold = std::max(1, otsu);
    const double ratio = std::clamp(weak_ratio, 0.0, 1.0);
    const int weak_threshold =
        std::min(255, static_cast<int>(std::lround(otsu + ratio * (255.0 - otsu))));
    std::vector<int> stack;
    stack.reserve(4096);
    const int cols = gray.cols;
    for (int y = 0; y < gray.rows; ++y) {
        const uint8_t* row = gray.ptr<uint8_t>(y);
        uint8_t* out = binary.ptr<uint8_t>(y);
        for (int x = 0; x < cols; ++x) {
            if (row[x] <= strong_threshold) {
                out[x] = 255;
                stack.push_back(y * cols + x);
            }
        }
    }
    static constexpr int kNeighborX[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static constexpr int kNeighborY[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    while (!stack.empty()) {
        const int index = stack.back();
        stack.pop_back();
        const int y = index / cols;
        const int x = index % cols;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kNeighborX[k];
            const int ny = y + kNeighborY[k];
            if (nx < 0 || ny < 0 || nx >= cols || ny >= gray.rows) {
                continue;
            }
            uint8_t& target = binary.at<uint8_t>(ny, nx);
            if (target == 0 && gray.at<uint8_t>(ny, nx) <= weak_threshold) {
                target = 255;
                stack.push_back(ny * cols + nx);
            }
        }
    }
    return binary;
}

} // namespace

InkMasks make_ink_masks(const cv::Mat& gray, double weak_ratio) {
    InkMasks masks;
    if (gray.empty()) {
        return masks;
    }
    masks.gray = gray;
    const int otsu = otsu_threshold(gray);
    masks.ink_full = ink_mask(gray, otsu);
    masks.ink_rich = hysteresis_ink(gray, otsu, weak_ratio);
    return masks;
}

}  // namespace aiaomr::measure::detail
