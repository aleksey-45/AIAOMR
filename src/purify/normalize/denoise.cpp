#include "denoise.hpp"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

namespace aiaomr::purify::detail {

void median_denoise(common::Image& image) {
    if (image.empty() || (image.channels != 1 && image.channels != 3)) {
        return;
    }
    cv::Mat src(image.height, image.width,
                image.channels == 3 ? CV_8UC3 : CV_8UC1, image.pixels.data());
    cv::Mat dst;
    cv::medianBlur(src, dst, 3);
    // 边界复制，像素顺序与输入一致；medianBlur 输出连续。
    std::copy(dst.data, dst.data + dst.total() * dst.elemSize(), image.pixels.begin());
}

}  // namespace aiaomr::purify::detail
