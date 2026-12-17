#include "rotate.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"

namespace aiaomr::purify::detail {
namespace {

constexpr double kZeroAngleDeg = 1e-6;

struct RotationPlan {
    cv::Mat matrix;
    int width{0};
    int height{0};
};

RotationPlan make_plan(int width, int height, double correction_deg) {
    RotationPlan plan;
    const double radians = correction_deg * std::numbers::pi / 180.0;
    const double cosine = std::cos(radians);
    const double sine = std::sin(radians);
    const double new_width = std::ceil(std::fabs(width * cosine) + std::fabs(height * sine));
    const double new_height = std::ceil(std::fabs(width * sine) + std::fabs(height * cosine));
    plan.width = std::max(1, static_cast<int>(std::lround(new_width)));
    plan.height = std::max(1, static_cast<int>(std::lround(new_height)));
    const cv::Point2d center((static_cast<double>(width) - 1.0) / 2.0,
                             (static_cast<double>(height) - 1.0) / 2.0);
    plan.matrix = cv::getRotationMatrix2D(center, correction_deg, 1.0);
    plan.matrix.at<double>(0, 2) += (plan.width - static_cast<double>(width)) / 2.0;
    plan.matrix.at<double>(1, 2) += (plan.height - static_cast<double>(height)) / 2.0;
    return plan;
}

} // namespace

Result<common::Image> rotate_to_level(const common::Image& image, double correction_deg) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    if (std::fabs(correction_deg) < kZeroAngleDeg) {
        return to_rgb(image);
    }
    const RotationPlan plan = make_plan(image.width, image.height, correction_deg);
    cv::Mat src(image.height, image.width, image.channels == 3 ? CV_8UC3 : CV_8UC1,
                const_cast<uint8_t*>(image.pixels.data()));
    cv::Mat dst;
    cv::warpAffine(src, dst, plan.matrix, cv::Size(plan.width, plan.height), cv::INTER_CUBIC,
                   cv::BORDER_CONSTANT, cv::Scalar(255, 255, 255));
    common::Image out;
    out.width = dst.cols;
    out.height = dst.rows;
    out.channels = dst.channels();
    out.pixels.assign(dst.data, dst.data + dst.total() * dst.elemSize());
    return out;
}

Result<common::Image> rotate_to_level_in_place(const common::Image& image, double correction_deg) {
    if (auto valid = common::validate_image(image); !valid) {
        return valid.error();
    }
    if (std::fabs(correction_deg) < kZeroAngleDeg) {
        return to_rgb(image);
    }
    const cv::Point2d center((static_cast<double>(image.width) - 1.0) / 2.0,
                             (static_cast<double>(image.height) - 1.0) / 2.0);
    const cv::Mat matrix = cv::getRotationMatrix2D(center, correction_deg, 1.0);
    cv::Mat src(image.height, image.width, image.channels == 3 ? CV_8UC3 : CV_8UC1,
                const_cast<uint8_t*>(image.pixels.data()));
    cv::Mat dst;
    cv::warpAffine(src, dst, matrix, cv::Size(image.width, image.height), cv::INTER_CUBIC,
                   cv::BORDER_CONSTANT, cv::Scalar(255, 255, 255));
    common::Image out;
    out.width = dst.cols;
    out.height = dst.rows;
    out.channels = dst.channels();
    out.pixels.assign(dst.data, dst.data + dst.total() * dst.elemSize());
    return out;
}

Result<Mask> rotate_mask_to_level(const Mask& mask, int width, int height, double correction_deg) {
    if (width <= 0 || height <= 0) {
        return common::make_error(common::ErrorCode::kImageInvalid,
                                  "invalid image size for mask rotation");
    }
    const RotationPlan plan = make_plan(width, height, correction_deg);
    Mask out;
    out.width = plan.width;
    out.height = plan.height;
    out.bits.assign(static_cast<std::size_t>(plan.width) * static_cast<std::size_t>(plan.height),
                    0);
    if (mask.empty() || mask.width != width || mask.height != height) {
        return out;
    }
    if (std::fabs(correction_deg) < kZeroAngleDeg) {
        out.bits = mask.bits;
        return out;
    }
    cv::Mat src(mask.height, mask.width, CV_8UC1, const_cast<uint8_t*>(mask.bits.data()));
    cv::Mat dst;
    cv::warpAffine(src, dst, plan.matrix, cv::Size(plan.width, plan.height), cv::INTER_NEAREST,
                   cv::BORDER_CONSTANT, cv::Scalar(0));
    out.bits.assign(dst.data, dst.data + dst.total() * dst.elemSize());
    return out;
}

} // namespace aiaomr::purify::detail
