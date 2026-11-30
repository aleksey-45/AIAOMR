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
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* source = image.row(y);
        uint8_t* target = canvas.ptr<uint8_t>(y);
        for (int x = 0; x < image.width; ++x) {
            if (image.channels == 1) {
                target[x] = source[x];
            } else {
                const int offset = x * image.channels;
                target[x] = static_cast<uint8_t>(
                    (static_cast<int>(source[offset]) + source[offset + 1] +
                     source[offset + 2]) /
                    3);
            }
        }
    }
    return canvas;
}

cv::Mat binary_ink(const cv::Mat& gray) {
    cv::Mat binary;
    cv::threshold(gray, binary, 0, 255, cv::THRESH_BINARY_INV | cv::THRESH_OTSU);
    return binary;
}

cv::Mat binary_ink_hysteresis(const cv::Mat& gray, double weak_ratio) {
    cv::Mat binary = cv::Mat::zeros(gray.size(), CV_8UC1);
    if (gray.empty()) {
        return binary;
    }
    cv::Mat scratch;
    const double otsu =
        cv::threshold(gray, scratch, 0, 255, cv::THRESH_BINARY_INV | cv::THRESH_OTSU);
    if (otsu <= 0.0) {
        return binary;
    }
    const int strong_threshold = std::max(1, static_cast<int>(std::lround(otsu)));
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

}  // namespace aiaomr::measure::detail
