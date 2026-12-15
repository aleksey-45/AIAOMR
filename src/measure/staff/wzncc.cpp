#include "wzncc.hpp"

#include <cmath>
#include <cstdint>

namespace aiaomr::measure::detail::wzncc {

double weighted_zncc(const cv::Mat& ink_patch, const cv::Mat& templ_image, const cv::Mat& weight,
                     const cv::Mat* weight_mask, double weight_mask_factor) {
    if (ink_patch.empty() || templ_image.size() != ink_patch.size() ||
        weight.size() != ink_patch.size()) {
        return 0.0;
    }
    if (weight_mask != nullptr && weight_mask->size() != ink_patch.size()) {
        return 0.0;
    }
    double sum_w = 0.0;
    double sum_i = 0.0;
    double sum_t = 0.0;
    for (int y = 0; y < ink_patch.rows; ++y) {
        const float* ink_row = ink_patch.ptr<float>(y);
        const float* templ_row = templ_image.ptr<float>(y);
        const float* weight_row = weight.ptr<float>(y);
        const uint8_t* mask_row = weight_mask != nullptr ? weight_mask->ptr<uint8_t>(y) : nullptr;
        for (int x = 0; x < ink_patch.cols; ++x) {
            double w = weight_row[x];
            if (mask_row != nullptr && mask_row[x] != 0) {
                w *= weight_mask_factor;
            }
            if (w <= 1e-4) {
                continue;
            }
            sum_w += w;
            sum_i += w * ink_row[x];
            sum_t += w * templ_row[x];
        }
    }
    if (sum_w <= 1e-6) {
        return 0.0;
    }
    const double mean_i = sum_i / sum_w;
    const double mean_t = sum_t / sum_w;
    double cov = 0.0;
    double var_i = 0.0;
    double var_t = 0.0;
    for (int y = 0; y < ink_patch.rows; ++y) {
        const float* ink_row = ink_patch.ptr<float>(y);
        const float* templ_row = templ_image.ptr<float>(y);
        const float* weight_row = weight.ptr<float>(y);
        const uint8_t* mask_row = weight_mask != nullptr ? weight_mask->ptr<uint8_t>(y) : nullptr;
        for (int x = 0; x < ink_patch.cols; ++x) {
            double w = weight_row[x];
            if (mask_row != nullptr && mask_row[x] != 0) {
                w *= weight_mask_factor;
            }
            if (w <= 1e-4) {
                continue;
            }
            const double di = ink_row[x] - mean_i;
            const double dt = templ_row[x] - mean_t;
            cov += w * di * dt;
            var_i += w * di * di;
            var_t += w * dt * dt;
        }
    }
    const double denominator = std::sqrt(var_i * var_t);
    return denominator > 1e-12 ? cov / denominator : 0.0;
}

} // namespace aiaomr::measure::detail::wzncc
