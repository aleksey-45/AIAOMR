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

namespace {

// 视频粗体“1”的顶部帽旗 + 右列竖干会被旧 P 字体模板匹配成 4（实测 da_shi 行模式页
// “21”读成“24”）。真 4 的横杠在字高中部、字形较宽；被判为 4 的字形如果很窄、右列竖干
// 贯穿、且横向长墨迹只出现在顶部帽旗，就改判 1。只在 video_scale 生效且只改 4→1，
// 不动其他数字（P 页细字 1 由模板正常读出）。
bool video_bold_one_shape(const cv::Mat& mask) {
    if (mask.empty() || mask.rows < 8 || mask.cols < 3) {
        return false;
    }
    const double aspect = static_cast<double>(mask.cols) / mask.rows;
    if (aspect > 0.55) {
        return false;
    }
    int stem_rows = 0;
    for (int y = 0; y < mask.rows; ++y) {
        if (mask.at<uchar>(y, mask.cols - 1) != 0) {
            ++stem_rows;
        }
    }
    if (stem_rows * 100 < mask.rows * 85) {
        return false;
    }
    const int long_run = std::max(3, mask.cols / 2);
    for (int y = 0; y < mask.rows; ++y) {
        int run = 0;
        int longest = 0;
        for (int x = 0; x < mask.cols; ++x) {
            if (mask.at<uchar>(y, x) != 0) {
                ++run;
                longest = std::max(longest, run);
            } else {
                run = 0;
            }
        }
        if (longest >= long_run && y > (mask.rows * 35) / 100) {
            return false;
        }
    }
    return true;
}

} // namespace

void fix_video_four_as_one(const cv::Mat& mask, bool video_scale, DigitMatch& match) {
    if (!video_scale || match.digit != 4) {
        return;
    }
    if (!video_bold_one_shape(mask)) {
        return;
    }
    match.digit = 1;
}

} // namespace aiaomr::skeleton::detail::printed
