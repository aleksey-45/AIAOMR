#pragma once

// measure 侧兼容层（T02，2026-12-23）：内核已迁至 aiaomr::common::glyph_match。
// 这里只做 cv::Mat / nested rows 与 common 视图的适配（scan_line 兼容包装）。
// 只允许 measure 内 include。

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

} // namespace compat_detail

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
