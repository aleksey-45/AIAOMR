#include "internal.hpp"

#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

// 粘连两位数字的候选拆分：列墨谷/模板得分搜索切点，输出两个紧 bbox 子字形。
// 只做候选生成；是否接受仍由调用方模板门/分类器决定。

namespace aiaomr::skeleton::detail::printed {
namespace {

constexpr double kSplitMinScore = 0.60;
// 首名-次名模板分差门：两个半字都要“明确是某个数字”，而不是“像数字的回环/字母半笔”
// （实测 45x30 的符头+加线、字母 H 的左右竖笔都会以 0.8+ 分拆成 4+8/1+1，margin 仅 0.00–0.09；
// 真实大号两位号 64/00/44/84 的 margin 在 0.11–0.19）。
constexpr double kSplitMinMargin = 0.10;
constexpr double kSplitMinHeightRatio = 0.70;
constexpr double kSplitMinAspect = 0.12;
constexpr double kSplitMaxAspect = 1.0;

cv::Rect ink_bounds(const cv::Mat& mask) {
    int left = mask.cols;
    int top = mask.rows;
    int right = -1;
    int bottom = -1;
    for (int y = 0; y < mask.rows; ++y) {
        const uchar* row = mask.ptr<uchar>(y);
        for (int x = 0; x < mask.cols; ++x) {
            if (row[x] == 0) {
                continue;
            }
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    if (right < left) {
        return {};
    }
    return cv::Rect{left, top, right - left + 1, bottom - top + 1};
}

Glyph crop_glyph(const Glyph& source, int x, int y, int width, int height) {
    Glyph glyph;
    glyph.rect = common::Rect{source.rect.x + x, source.rect.y + y, width, height};
    glyph.mask = source.mask(cv::Rect{x, y, width, height}).clone();
    glyph.gray = source.gray(cv::Rect{x, y, width, height}).clone();
    return glyph;
}

std::optional<common::glyph_match::GlyphMatch> digit_score(const Glyph& glyph) {
    const common::glyph_match::BinaryImageView view{glyph.mask.ptr<std::uint8_t>(), glyph.mask.cols,
                                                    glyph.mask.rows,
                                                    static_cast<int>(glyph.mask.step)};
    common::glyph_match::GlyphMatch match =
        common::glyph_match::classify_printed_digit(view, 0.0, 0.0);
    if (match.digit < 0 || match.score <= 0.0) {
        return std::nullopt;
    }
    return match;
}

struct SplitChoice {
    Glyph left;
    Glyph right;
    double score{0.0};
};

} // namespace

std::vector<Glyph> split_touching_digits(const Glyph& glyph, double deg, double min_height_deg,
                                         double max_height_deg) {
    std::vector<Glyph> parts;
    if (deg <= 0.0 || glyph.rect.height <= 0 || glyph.rect.width <= 0 || glyph.mask.empty() ||
        glyph.gray.empty()) {
        return parts;
    }
    const int height = glyph.rect.height;
    const int width = glyph.rect.width;
    const double height_deg = static_cast<double>(height) / deg;
    if (height_deg < min_height_deg || height_deg > max_height_deg) {
        return parts;
    }
    // 触摸粘连的两位号必是两个“宽数字”（0/4/6/8/9 等；这类谱上的前导 "1" 总是独立字形），
    // 实测大号两位号 aspect 1.24–1.50；aspect≈1.0–1.10 的宽字形是 H/B/带弧线的 8 等字母或符头，
    // 拆开会变成 1+1/1+4，故把整字 aspect 下限抬到 1.15。
    const double aspect = static_cast<double>(width) / height;
    if (aspect < 1.15 || aspect > 2.1) {
        return parts;
    }
    // 半字最小宽按字高取比例（不写死 px）；宽于 1.01deg 的字高下它只起防退化保护。
    const int min_width = std::max(2, height / 10);
    std::optional<SplitChoice> best;
    const int first = std::max(min_width, static_cast<int>(width * 0.30));
    const int last = std::min(width - min_width, static_cast<int>(width * 0.70));
    for (int cut = first; cut <= last; ++cut) {
        for (int drop_left = 0; drop_left <= 2; ++drop_left) {
            for (int drop_right = 0; drop_right <= 2; ++drop_right) {
                const int left_end = cut - drop_left;
                const int right_start = cut + drop_right;
                if (left_end < min_width || width - right_start < min_width) {
                    continue;
                }
                const cv::Rect left_box = ink_bounds(glyph.mask.colRange(0, left_end));
                const cv::Rect right_box = ink_bounds(glyph.mask.colRange(right_start, width));
                if (left_box.width < min_width || right_box.width < min_width) {
                    continue;
                }
                if (left_box.height < kSplitMinHeightRatio * height ||
                    right_box.height < kSplitMinHeightRatio * height) {
                    continue;
                }
                const double left_aspect = static_cast<double>(left_box.width) / left_box.height;
                const double right_aspect = static_cast<double>(right_box.width) / right_box.height;
                if (left_aspect < kSplitMinAspect || left_aspect > kSplitMaxAspect ||
                    right_aspect < kSplitMinAspect || right_aspect > kSplitMaxAspect) {
                    continue;
                }
                Glyph left =
                    crop_glyph(glyph, left_box.x, left_box.y, left_box.width, left_box.height);
                Glyph right = crop_glyph(glyph, right_start + right_box.x, right_box.y,
                                         right_box.width, right_box.height);
                const std::optional<common::glyph_match::GlyphMatch> left_match = digit_score(left);
                const std::optional<common::glyph_match::GlyphMatch> right_match =
                    digit_score(right);
                if (!left_match || !right_match) {
                    continue;
                }
                const double score = std::min(left_match->score, right_match->score);
                const double margin = std::min(left_match->margin, right_match->margin);
                if (score < kSplitMinScore || margin < kSplitMinMargin) {
                    continue;
                }
                if (!best || score > best->score) {
                    best = SplitChoice{std::move(left), std::move(right), score};
                }
            }
        }
    }
    if (!best) {
        return parts;
    }
    parts.push_back(std::move(best->left));
    parts.push_back(std::move(best->right));
    return parts;
}

} // namespace aiaomr::skeleton::detail::printed
