#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

#include <opencv2/core.hpp>

// 印刷号单字模板匹配：旧 16x24 三粗细变体打分 + 视频粗体 4→1 形态纠正。

namespace aiaomr::skeleton::detail::printed {

// 在候选标签集合里取 0–9 模板分最高者；模板用 3 个粗细变体（原二值/膨胀 1/膨胀 2），
// 以兼容真实印刷体比旧模板粗的情况（实测粗体 1/3/5 用单模板只有 0.61–0.78）。
DigitMatch match_digit(const Canvas& normalized, const std::array<bool, 10>& allowed, double accept,
                       double margin) {
    const DigitSet& set = digit_templates();
    DigitMatch match;
    for (int digit = 0; digit < 10; ++digit) {
        if (!allowed[static_cast<std::size_t>(digit)]) {
            continue;
        }
        const DigitTemplate& tmpl = set.digits[static_cast<std::size_t>(digit)];
        const float score = std::max({cosine(normalized, tmpl.raw, tmpl.norm_raw),
                                      cosine(normalized, tmpl.dilate1, tmpl.norm_dilate1),
                                      cosine(normalized, tmpl.dilate2, tmpl.norm_dilate2)});
        if (score > match.score) {
            match.runner_up = match.score;
            match.digit = digit;
            match.score = score;
        } else if (score > match.runner_up) {
            match.runner_up = score;
        }
    }
    match.accepted =
        match.digit >= 0 && match.score >= accept && (match.score - match.runner_up) >= margin;
    return match;
}


} // namespace aiaomr::skeleton::detail::printed
