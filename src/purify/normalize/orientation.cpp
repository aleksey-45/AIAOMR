#include "orientation.hpp"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

common::Image from_mat(const cv::Mat& mat) {
    common::Image image;
    image.width = mat.cols;
    image.height = mat.rows;
    image.channels = mat.channels();
    image.pixels.assign(mat.data, mat.data + mat.total() * mat.elemSize());
    return image;
}

}  // namespace

Result<common::Image> orient(const common::Image& image) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    return to_rgb(image);
}

common::Image rotate_quarter(const common::Image& image, QuarterTurn turn) {
    if (!common::validate_image(image)) {
        return {};
    }
    if (turn == QuarterTurn::k0) {
        return to_rgb(image);
    }
    cv::Mat src(image.height, image.width,
                image.channels == 3 ? CV_8UC3 : CV_8UC1,
                const_cast<uint8_t*>(image.pixels.data()));
    cv::Mat dst;
    switch (turn) {
        case QuarterTurn::k90:
            cv::rotate(src, dst, cv::ROTATE_90_CLOCKWISE);
            break;
        case QuarterTurn::k180:
            cv::rotate(src, dst, cv::ROTATE_180);
            break;
        case QuarterTurn::k270:
            cv::rotate(src, dst, cv::ROTATE_90_COUNTERCLOCKWISE);
            break;
        case QuarterTurn::k0:
            return to_rgb(image);
    }
    if (!dst.isContinuous()) {
        dst = dst.clone();
    }
    return from_mat(dst);
}

}  // namespace aiaomr::purify::detail
