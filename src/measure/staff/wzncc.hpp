#pragma once

// measure/staff 兼容层（T02，2026-12-23）：加权 ZNCC 数学已迁至
// aiaomr::common::glyph_match（weighted_zncc）。这里保留原 cv::Mat 调用签名与旧退化边界
// （空/尺寸不符/权重图缺失 → 0）；head/candidate.cpp 的调用点无需改动。

#include <cstddef>
#include <cstdint>

#include <opencv2/core.hpp>

#include "aiaomr/common/glyph_match/glyph_match.hpp"

namespace aiaomr::measure::detail::wzncc {
namespace compat_detail {

inline common::glyph_match::FloatImageView float_view(const cv::Mat& values) {
    if (values.empty()) {
        return {};
    }
    return common::glyph_match::FloatImageView{values.ptr<float>(), values.cols, values.rows,
                                               static_cast<int>(values.step / sizeof(float))};
}

inline common::glyph_match::BinaryImageView binary_view(const cv::Mat& values) {
    if (values.empty()) {
        return {};
    }
    return common::glyph_match::BinaryImageView{values.ptr<std::uint8_t>(), values.cols,
                                                values.rows, static_cast<int>(values.step)};
}

} // namespace compat_detail

// 加权 ZNCC：Σw(I−μI)(T−μT) / sqrt(Σw(I−μI)²·Σw(T−μT)²)。
// ink_patch/templ_image/weight 均为 CV_32F 且同尺寸；weight_mask 非空（CV_8U、同尺寸）时，
// mask 非 0 像素的权重再乘 weight_mask_factor。实际计算在 common::glyph_match::weighted_zncc。
inline double weighted_zncc(const cv::Mat& ink_patch, const cv::Mat& templ_image,
                            const cv::Mat& weight, const cv::Mat* weight_mask = nullptr,
                            double weight_mask_factor = 1.0) {
    if (ink_patch.empty() || templ_image.size() != ink_patch.size() ||
        weight.size() != ink_patch.size()) {
        return 0.0;
    }
    if (weight_mask != nullptr && weight_mask->size() != ink_patch.size()) {
        return 0.0;
    }
    common::glyph_match::BinaryImageView mask_view;
    const common::glyph_match::BinaryImageView* mask_ptr = nullptr;
    if (weight_mask != nullptr) {
        mask_view = compat_detail::binary_view(*weight_mask);
        if (mask_view.empty()) {
            return 0.0;
        }
        mask_ptr = &mask_view;
    }
    return common::glyph_match::weighted_zncc(
        compat_detail::float_view(ink_patch), compat_detail::float_view(templ_image),
        compat_detail::float_view(weight), mask_ptr, weight_mask_factor);
}

} // namespace aiaomr::measure::detail::wzncc
