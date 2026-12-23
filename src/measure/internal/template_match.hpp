#pragma once

// measure 侧兼容层（T02，2026-12-23）：内核已迁至 aiaomr::common::glyph_match
// （binary F1 重采样/评分/scan_line + soft 加权 ZNCC）。这里只做 cv::Mat / ASCII rows
// 与 common 视图的适配，保留 rest_template.cpp、marks/accidental_scan.cpp 原调用签名；
// 数学与旧实现（原 staff/rest/rest_template_match.cpp）等价。只允许 measure 内 include。

#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/glyph_match/glyph_match.hpp"

namespace aiaomr::measure::detail::templ {

using common::glyph_match::ShapeGate;
using common::glyph_match::TemplateScore;

namespace compat_detail {

inline common::glyph_match::BinaryImageView binary_view(const cv::Mat& binary) {
    if (binary.empty()) {
        return {};
    }
    return common::glyph_match::BinaryImageView{binary.ptr<std::uint8_t>(), binary.cols,
                                                binary.rows, static_cast<int>(binary.step)};
}

inline common::glyph_match::BinaryTemplate
to_binary_template(const std::vector<std::vector<std::uint8_t>>& rows) {
    common::glyph_match::BinaryTemplate tmpl;
    if (rows.empty() || rows.front().empty()) {
        return tmpl;
    }
    tmpl.width = static_cast<int>(rows.front().size());
    tmpl.height = static_cast<int>(rows.size());
    tmpl.pixels.assign(static_cast<std::size_t>(tmpl.width) * static_cast<std::size_t>(tmpl.height),
                       0);
    for (int y = 0; y < tmpl.height; ++y) {
        const std::vector<std::uint8_t>& row = rows[static_cast<std::size_t>(y)];
        for (int x = 0; x < tmpl.width && x < static_cast<int>(row.size()); ++x) {
            tmpl.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(tmpl.width) +
                        static_cast<std::size_t>(x)] =
                row[static_cast<std::size_t>(x)] != 0 ? 1 : 0;
        }
    }
    return tmpl;
}

inline std::vector<std::vector<std::uint8_t>>
to_rows(const common::glyph_match::BinaryTemplate& tmpl) {
    if (tmpl.empty()) {
        return {};
    }
    std::vector<std::vector<std::uint8_t>> rows(
        static_cast<std::size_t>(tmpl.height),
        std::vector<std::uint8_t>(static_cast<std::size_t>(tmpl.width), 0));
    for (int y = 0; y < tmpl.height; ++y) {
        for (int x = 0; x < tmpl.width; ++x) {
            rows[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] =
                tmpl.at(x, y) != 0 ? 1 : 0;
        }
    }
    return rows;
}

} // namespace compat_detail

// 把 deg=17 基准模板按目标宽度/高度最近邻缩放（与旧 rest 内核一致）。
inline std::vector<std::vector<std::uint8_t>> resample_template(const char* const* rows, int base_w,
                                                                int base_h, int width, int height) {
    return compat_detail::to_rows(
        common::glyph_match::resample_binary_rows(rows, base_w, base_h, width, height));
}

// 在 (x,y) 处对二值目标评分；覆盖率与精确率允许 1px 邻域（common::glyph_match）。
inline TemplateScore score_at(const cv::Mat& binary,
                              const std::vector<std::vector<std::uint8_t>>& tmpl, int x, int y) {
    const common::glyph_match::BinaryImageView view = compat_detail::binary_view(binary);
    if (view.empty()) {
        return {};
    }
    const common::glyph_match::BinaryTemplate flat = compat_detail::to_binary_template(tmpl);
    if (flat.empty()) {
        return {};
    }
    return common::glyph_match::score_binary_at(view, flat, x, y);
}

inline bool passes(const TemplateScore& score, const ShapeGate& gate) {
    return common::glyph_match::passes(score, gate);
}

// 固定在 anchor_y 锚点、x 全宽扫描；center_anchor=false 表示模板底边贴锚点线。
inline std::vector<TemplateScore> scan_line(const cv::Mat& binary,
                                            const std::vector<std::vector<std::uint8_t>>& tmpl,
                                            int anchor_y, bool center_anchor,
                                            const ShapeGate& gate) {
    const common::glyph_match::BinaryImageView view = compat_detail::binary_view(binary);
    if (view.empty()) {
        return {};
    }
    const common::glyph_match::BinaryTemplate flat = compat_detail::to_binary_template(tmpl);
    if (flat.empty()) {
        return {};
    }
    return common::glyph_match::scan_line_binary(view, flat, anchor_y, center_anchor, gate);
}

} // namespace aiaomr::measure::detail::templ
