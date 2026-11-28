#include "printed_chain.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace aiaomr::skeleton::detail::printed {

namespace {

// 拆字列墨谷判据的几何下限：太小的连通域不可能是两位数。
constexpr int kMinSplitGlyphWidthPx = 4;
constexpr int kMinSplitGlyphHeightPx = 2;

// 在候选标签集合里取 0–9 模板分最高者；模板用 3 个粗细变体（原二值/膨胀 1/膨胀 2），
// 以兼容真实印刷体比旧模板粗的情况（实测粗体 1/3/5 用单模板只有 0.61–0.78）。
DigitMatch match_digit(const Canvas& normalized, const std::array<bool, 10>& allowed,
                       double accept, double margin) {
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
    match.accepted = match.digit >= 0 && match.score >= accept &&
                     (match.score - match.runner_up) >= margin;
    return match;
}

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

void fix_video_four_as_one(const cv::Mat& mask, bool video_scale, DigitMatch& match) {
    if (!video_scale || match.digit != 4) {
        return;
    }
    if (!video_bold_one_shape(mask)) {
        return;
    }
    match.digit = 1;
}

// 号行搜索带（页面坐标）：上方宽搜带 + 所有格子的横向范围。
struct NumberBand {
    int y0{0};
    int y1{0};
    int x0{0};
    int x1{0};
};

// 深/浅灰数字候选：先按字号/长宽比/面积/合并规则过滤并并成 token，再逐字读模板。
// 页级 cut 与局部阈值两路都走同一套门槛，保证“放宽灰度”不会顺带放宽几何。
std::vector<Token> tokens_from_glyphs(std::vector<Glyph> candidates, double deg,
                                      double staff_top, bool video_scale,
                                      const NumberScale& scale,
                                      const SkeletonThresholds::Printed& p) {
    std::vector<Glyph> filtered;
    filtered.reserve(candidates.size());
    for (Glyph& glyph : candidates) {
        const double height_deg = glyph.rect.height / deg;
        const double aspect = static_cast<double>(glyph.rect.width) / glyph.rect.height;
        const double area_deg2 =
            static_cast<double>(glyph.rect.width) * glyph.rect.height / (deg * deg);
        if (height_deg < p.glyph_search_min_height_deg ||
            height_deg > p.glyph_search_max_height_deg) {
            continue;
        }
        if (aspect < p.glyph_min_aspect || aspect > p.glyph_max_aspect) {
            continue;
        }
        if (area_deg2 < p.glyph_min_area_deg2) {
            continue;
        }
        // V 尺度旧实现先按字号带预滤：1×6px 斑点并进 token 会毁掉整号（花火 72）。
        if (video_scale &&
            (height_deg < scale.glyph_min_h_deg || height_deg > scale.glyph_max_h_deg)) {
            continue;
        }
        filtered.push_back(std::move(glyph));
    }
    // 多位数合并：只把底边/字高一致的相邻字形归一组；不兼容的字形另起一组，
    // 避免谱面上方其它文字把真号整组毁掉（旧实现先按 x 合并再整组拒收）。
    std::vector<Token> tokens;
    for (Glyph& glyph : filtered) {
        if (!tokens.empty()) {
            const Token& last = tokens.back();
            const Glyph& anchor = last.glyphs.front();
            const bool near = static_cast<double>(glyph.rect.x - last.glyphs.back().rect.x1()) <=
                              scale.merge_gap_deg * deg;
            const bool same_bottom =
                std::abs((glyph.rect.y + glyph.rect.height) -
                         (anchor.rect.y + anchor.rect.height)) <= scale.merge_dy_deg * deg;
            const bool same_height =
                std::abs(glyph.rect.height - anchor.rect.height) <=
                scale.merge_dh_ratio * anchor.rect.height;
            if (near && same_bottom && same_height) {
                tokens.back().glyphs.push_back(std::move(glyph));
                continue;
            }
        }
        Token token;
        token.glyphs.push_back(std::move(glyph));
        tokens.push_back(std::move(token));
    }
    for (Token& token : tokens) {
        const Glyph& first = token.glyphs.front();
        const Glyph& last = token.glyphs.back();
        token.center_x = (first.rect.x + last.rect.x1()) / 2.0;
        const int bottom = first.rect.y + first.rect.height;
        token.gap_deg = (staff_top - bottom) / deg;
        token.size_ok = static_cast<int>(token.glyphs.size()) <= p.max_digits;
        bool all_read = true;
        std::string text;
        token.min_score = 1.0;
        token.min_margin = 1.0;
        for (const Glyph& glyph : token.glyphs) {
            const double height_deg = glyph.rect.height / deg;
            if (height_deg < scale.glyph_min_h_deg || height_deg > scale.glyph_max_h_deg) {
                token.size_ok = false;
            }
            const Canvas normalized = normalize_glyph(glyph.mask);
            std::array<bool, 10> allowed{};
            allowed.fill(true);
            DigitMatch match = match_digit(
                normalized, allowed, scale.digit_accept, video_scale ? 0.0 : p.digit_margin);
            fix_video_four_as_one(glyph.mask, video_scale, match);
            token.digits.push_back(match.accepted ? match.digit : -1);
            if (!match.accepted) {
                all_read = false;
                token.min_score = 0.0;
                token.min_margin = 0.0;
                continue;
            }
            token.min_score = std::min(token.min_score, static_cast<double>(match.score));
            token.min_margin = std::min(
                token.min_margin, static_cast<double>(match.score - match.runner_up));
            text.push_back(static_cast<char>('0' + match.digit));
        }
        if (all_read && !text.empty() && !(text.size() > 1 && text.front() == '0')) {
            token.value = std::stoi(text);
        }
    }
    return tokens;
}

// 号行搜索带的局部灰度阈值：视频缩放下号是浅灰（笔画灰度约 185–215），页级 cut
// 会让字形断裂或让相邻笔画粘连。带内几乎全是纸，所以用带均值减 offset 得到阈值，
// 只允许相对页级 cut 抬高（上限 local_cut_max_raise），并夹在参数区间内。
double relaxed_number_cut(const Gray& gray, double page_cut, const NumberBand& band,
                          const NumberScale& scale) {
    if (!scale.relaxed_number_cut || scale.local_cut_max_raise <= 0.0) {
        return page_cut;
    }
    const int left = std::clamp(band.x0, 0, gray.width);
    const int right = std::clamp(band.x1, 0, gray.width);
    const int top = std::clamp(band.y0, 0, gray.height);
    const int bottom = std::clamp(band.y1, 0, gray.height);
    if (right <= left || bottom <= top) {
        return page_cut;
    }
    long long sum = 0;
    long long count = 0;
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            sum += static_cast<long long>(gray.at(x, y));
            ++count;
        }
    }
    if (count <= 0) {
        return page_cut;
    }
    const double mean = static_cast<double>(sum) / static_cast<double>(count);
    double cut = mean - scale.local_cut_offset;
    cut = std::clamp(cut, page_cut, page_cut + scale.local_cut_max_raise);
    return std::clamp(cut, scale.local_cut_min, scale.local_cut_max);
}

// 找宽块可拆的列：在中间区域取列墨数最小列，要求明显低于中位列墨数（谷）。
int find_split_column(const cv::Mat& mask, const NumberScale& scale) {
    const int width = mask.cols;
    if (width < kMinSplitGlyphWidthPx || mask.rows < kMinSplitGlyphHeightPx) {
        return -1;
    }
    std::vector<int> column_ink(static_cast<std::size_t>(width), 0);
    for (int y = 0; y < mask.rows; ++y) {
        for (int x = 0; x < width; ++x) {
            if (mask.at<uchar>(y, x) != 0) {
                ++column_ink[static_cast<std::size_t>(x)];
            }
        }
    }
    const int low = std::max(
        1, static_cast<int>(std::lround(width * scale.merged_digit_window_min_ratio)));
    const int high = std::min(
        width - 2, static_cast<int>(std::lround(width * scale.merged_digit_window_max_ratio)));
    if (high <= low) {
        return -1;
    }
    int best = low;
    for (int x = low; x <= high; ++x) {
        if (column_ink[static_cast<std::size_t>(x)] <
            column_ink[static_cast<std::size_t>(best)]) {
            best = x;
        }
    }
    std::vector<int> positive;
    positive.reserve(static_cast<std::size_t>(width));
    for (const int ink : column_ink) {
        if (ink > 0) {
            positive.push_back(ink);
        }
    }
    if (positive.empty()) {
        return -1;
    }
    std::sort(positive.begin(), positive.end());
    const int median = positive[positive.size() / 2];
    if (median <= 1 ||
        static_cast<double>(column_ink[static_cast<std::size_t>(best)]) >
            scale.merged_digit_valley_ratio * static_cast<double>(median)) {
        return -1;
    }
    return best;
}

// 按列把宽块切成左右两块（丢掉谷列本身）；空块返回 nullopt。
std::optional<std::pair<Glyph, Glyph>> split_glyph_at(const Glyph& glyph, int split) {
    const auto make_part = [&glyph](int x0, int x1) -> std::optional<Glyph> {
        if (x1 <= x0) {
            return std::nullopt;
        }
        const cv::Rect window(x0, 0, x1 - x0, glyph.mask.rows);
        const cv::Mat part_mask = glyph.mask(window).clone();
        const cv::Mat part_gray = glyph.gray(window).clone();
        int left = part_mask.cols;
        int top = part_mask.rows;
        int right = -1;
        int bottom = -1;
        for (int y = 0; y < part_mask.rows; ++y) {
            for (int x = 0; x < part_mask.cols; ++x) {
                if (part_mask.at<uchar>(y, x) == 0) {
                    continue;
                }
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
        }
        if (right < left || bottom < top) {
            return std::nullopt;
        }
        const cv::Rect tight(left, top, right - left + 1, bottom - top + 1);
        Glyph piece;
        piece.rect = common::Rect{glyph.rect.x + x0 + left, glyph.rect.y + top,
                                  tight.width, tight.height};
        piece.mask = part_mask(tight).clone();
        piece.gray = part_gray(tight).clone();
        return piece;
    };
    std::optional<Glyph> left = make_part(0, split);
    std::optional<Glyph> right = make_part(split + 1, glyph.mask.cols);
    if (!left || !right) {
        return std::nullopt;
    }
    return std::make_pair(std::move(*left), std::move(*right));
}

// 拆出的每块必须独立通过尺寸/长宽比/面积与数字模板门槛，否则整块放弃：
// 宁可不 recover，也不能把噪声/头符凑成两个假数字。
bool plausible_digit(const Glyph& glyph, double deg, const NumberScale& scale, bool video_scale,
                     const SkeletonThresholds::Printed& p) {
    if (glyph.rect.height <= 0) {
        return false;
    }
    const double height_deg = glyph.rect.height / deg;
    const double aspect = static_cast<double>(glyph.rect.width) / glyph.rect.height;
    const double area_deg2 =
        static_cast<double>(glyph.rect.width) * glyph.rect.height / (deg * deg);
    if (height_deg < scale.glyph_min_h_deg || height_deg > scale.glyph_max_h_deg) {
        return false;
    }
    if (aspect < p.glyph_min_aspect || aspect > p.glyph_max_aspect) {
        return false;
    }
    if (area_deg2 < p.glyph_min_area_deg2) {
        return false;
    }
    std::array<bool, 10> allowed{};
    allowed.fill(true);
    DigitMatch match = match_digit(normalize_glyph(glyph.mask), allowed, scale.digit_accept, 0.0);
    fix_video_four_as_one(glyph.mask, video_scale, match);
    return match.accepted;
}

// 两位数字在横杠处粘连时是一个宽连通域，长宽比门槛会整块拒收；这里按列墨谷拆成
// 单字块，拆完逐块过数字门槛。拆不动/拆出非数字就保留原块（后续仍会被门槛拒收）。
std::vector<Glyph> split_merged_digits(std::vector<Glyph> glyphs, double deg,
                                       const NumberScale& scale, bool video_scale,
                                       const SkeletonThresholds::Printed& p) {
    if (!scale.split_merged_digits || scale.merged_digit_max_digits < 2) {
        return glyphs;
    }
    std::vector<Glyph> out;
    out.reserve(glyphs.size());
    for (Glyph& glyph : glyphs) {
        if (glyph.rect.height <= 0) {
            out.push_back(std::move(glyph));
            continue;
        }
        const double aspect = static_cast<double>(glyph.rect.width) / glyph.rect.height;
        const double height_deg = glyph.rect.height / deg;
        if (aspect <= scale.merged_digit_min_aspect ||
            aspect > scale.merged_digit_max_aspect ||
            height_deg < scale.glyph_min_h_deg || height_deg > scale.glyph_max_h_deg) {
            out.push_back(std::move(glyph));
            continue;
        }
        std::vector<Glyph> pieces;
        pieces.push_back(glyph);
        bool split_any = false;
        for (int round = 0; round < scale.merged_digit_max_digits - 1; ++round) {
            std::vector<Glyph> next;
            bool changed = false;
            for (const Glyph& piece : pieces) {
                if (piece.rect.height <= 0 ||
                    static_cast<double>(piece.rect.width) / piece.rect.height <=
                        scale.merged_digit_min_aspect) {
                    next.push_back(piece);
                    continue;
                }
                const int split = find_split_column(piece.mask, scale);
                std::optional<std::pair<Glyph, Glyph>> halves;
                if (split >= 0) {
                    halves = split_glyph_at(piece, split);
                }
                if (!halves) {
                    next.push_back(piece);
                    continue;
                }
                next.push_back(std::move(halves->first));
                next.push_back(std::move(halves->second));
                changed = true;
                split_any = true;
            }
            pieces = std::move(next);
            if (!changed) {
                break;
            }
        }
        bool plausible = split_any && pieces.size() >= 2 &&
                         static_cast<int>(pieces.size()) <= scale.merged_digit_max_digits;
        if (plausible) {
            for (const Glyph& piece : pieces) {
                if (!plausible_digit(piece, deg, scale, video_scale, p)) {
                    plausible = false;
                    break;
                }
            }
        }
        if (!plausible) {
            out.push_back(std::move(glyph));
            continue;
        }
        for (Glyph& piece : pieces) {
            out.push_back(std::move(piece));
        }
    }
    std::sort(out.begin(), out.end(), [](const Glyph& first, const Glyph& second) {
        return first.rect.x < second.rect.x;
    });
    return out;
}

NumberBand number_band(const SystemCore& system, const std::vector<common::Rect>& boxes,
                       const SkeletonThresholds::Printed& p) {
    const double deg = system.deg;
    NumberBand band;
    band.y0 = static_cast<int>(
        std::lround(system.staff_lines.front() - p.search_max_deg * deg));
    band.y1 = static_cast<int>(
        std::lround(system.staff_lines.front() - p.search_min_deg * deg));
    band.x0 = static_cast<int>(std::lround(static_cast<double>(boxes.front().x) - 1.0 * deg));
    band.x1 = boxes.back().x1() + 1;
    return band;
}

std::vector<Glyph> component_glyphs_in_band(const Gray& gray, double cut,
                                            const NumberBand& band,
                                            const SystemCore& system,
                                            const SkeletonThresholds& thresholds) {
    return component_glyphs(gray, cut, band.y0, band.y1, band.x0, band.x1,
                            system.staff_lines, thresholds);
}

std::vector<Token> number_tokens(const Gray& gray, double cut, const SystemCore& system,
                                 const std::vector<common::Rect>& boxes, bool video_scale,
                                 const SkeletonThresholds& thresholds) {
    std::vector<Token> tokens;
    if (boxes.empty() || system.staff_lines.empty()) {
        return tokens;
    }
    const SkeletonThresholds::Printed& p = thresholds.printed;
    const NumberScale scale = number_scale(video_scale, thresholds);
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const NumberBand band = number_band(system, boxes, p);

    // 页级 cut 的 token 就是现有行为：所有已读出的号走这一路，保证读数不被替换。
    tokens = tokens_from_glyphs(
        component_glyphs_in_band(gray, cut, band, system, thresholds), deg, staff_top,
        video_scale, scale, p);
    if (!scale.relaxed_number_cut && !scale.split_merged_digits) {
        return tokens;
    }

    // 局部阈值/拆粘连只用于补齐页级 cut 没给出 token 的位置；新增 token 还必须过
    // 更高的模板分差闸，宁可少 recover 也不新增误读。
    const double relaxed_cut = relaxed_number_cut(gray, cut, band, scale);
    std::vector<Glyph> relaxed_glyphs =
        component_glyphs_in_band(gray, relaxed_cut, band, system, thresholds);
    relaxed_glyphs = split_merged_digits(std::move(relaxed_glyphs), deg, scale, video_scale, p);
    const std::vector<Token> relaxed_tokens = tokens_from_glyphs(
        std::move(relaxed_glyphs), deg, staff_top, video_scale, scale, p);
    const double center_gap = scale.recovered_center_gap_deg * deg;
    for (const Token& candidate : relaxed_tokens) {
        if (candidate.value <= 0 || candidate.min_margin < scale.recovered_digit_margin) {
            continue;
        }
        const bool covered =
            std::any_of(tokens.begin(), tokens.end(), [&candidate, center_gap](const Token& token) {
                return std::abs(token.center_x - candidate.center_x) <= center_gap;
            });
        if (!covered) {
            tokens.push_back(candidate);
        }
    }
    std::sort(tokens.begin(), tokens.end(), [](const Token& first, const Token& second) {
        return first.center_x < second.center_x;
    });
    return tokens;
}

std::string describe_box_reason(const Token& token, const NumberScale& scale) {
    if (token.gap_deg < scale.band_min_gap_deg || token.gap_deg > scale.band_max_gap_deg) {
        return "number_off_staff";
    }
    if (!token.size_ok) {
        return "number_size_out_of_band";
    }
    if (token.value <= 0) {
        return "number_unreadable";
    }
    return std::string();
}

}  // namespace

NumberScale number_scale(bool video_scale, const SkeletonThresholds& thresholds) {
    const SkeletonThresholds::Printed& p = thresholds.printed;
    NumberScale scale;
    if (video_scale) {
        scale.band_min_gap_deg = p.video_band_min_deg;
        scale.band_max_gap_deg = p.band_max_deg;
        scale.glyph_min_h_deg = p.video_glyph_min_height_deg;
        scale.glyph_max_h_deg = p.video_glyph_max_height_deg;
        scale.digit_accept = p.video_digit_accept;
        scale.merge_gap_deg = p.video_merge_gap_deg;
        scale.merge_dy_deg = p.video_merge_dy_deg;
        scale.merge_dh_ratio = p.video_merge_dh_ratio;
        scale.anchor_tol_deg = p.video_anchor_tol_deg;
        scale.relaxed_number_cut = p.video_relaxed_number_cut;
        scale.local_cut_offset = p.video_local_cut_offset;
        scale.local_cut_max_raise = p.video_local_cut_max_raise;
        scale.local_cut_min = p.video_local_cut_min;
        scale.local_cut_max = p.video_local_cut_max;
        scale.split_merged_digits = p.video_split_merged_digits;
        scale.merged_digit_min_aspect = p.video_merged_digit_min_aspect;
        scale.merged_digit_max_aspect = p.video_merged_digit_max_aspect;
        scale.merged_digit_window_min_ratio = p.video_merged_digit_window_min_ratio;
        scale.merged_digit_window_max_ratio = p.video_merged_digit_window_max_ratio;
        scale.merged_digit_valley_ratio = p.video_merged_digit_valley_ratio;
        scale.merged_digit_max_digits = p.video_merged_digit_max_digits;
        scale.recovered_digit_margin = p.video_recovered_digit_margin;
        scale.recovered_center_gap_deg = p.video_recovered_center_gap_deg;
        return scale;
    }
    scale.band_min_gap_deg = p.band_min_deg;
    scale.band_max_gap_deg = p.band_max_deg;
    scale.glyph_min_h_deg = p.glyph_min_height_deg;
    scale.glyph_max_h_deg = p.glyph_max_height_deg;
    scale.digit_accept = p.digit_accept;
    scale.merge_gap_deg = p.merge_gap_deg;
    scale.merge_dy_deg = p.merge_dy_deg;
    scale.merge_dh_ratio = p.merge_dh_ratio;
    scale.anchor_tol_deg = p.anchor_tol_deg;
    return scale;
}

std::optional<int> anchor_box(const std::vector<common::Rect>& boxes, double center_x, double deg,
                              double tol_deg) {
    int best_index = -1;
    double best_distance = 0.0;
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        const double distance = std::abs(center_x - boxes[index].x);
        if (best_index < 0 || distance < best_distance) {
            best_index = static_cast<int>(index);
            best_distance = distance;
        }
    }
    if (best_index < 0 || best_distance > tol_deg * deg) {
        return std::nullopt;
    }
    return best_index;
}

// 印刷号读取（① 小节线锚定 + ② 首格弱锚定）；返回全部候选 token 供诊断证据复用。
std::vector<Token> read_printed_numbers(const Gray& gray, const SystemCore& system,
                                        const std::vector<common::Rect>& boxes, double cut,
                                        bool video_scale, const SkeletonThresholds& thresholds,
                                        const NumberScale& scale, PrintedChain& chain) {
    const double deg = system.deg;
    const std::vector<Token> tokens =
        number_tokens(gray, cut, system, boxes, video_scale, thresholds);

    // ① 小节线锚定：号中心落在某条切分线 ±tol deg 内。先按锚点分配，剩下的候选留给首格。
    std::vector<std::vector<const Token*>> anchored(boxes.size());
    std::vector<const Token*> leftovers;
    for (const Token& token : tokens) {
        const std::optional<int> index =
            anchor_box(boxes, token.center_x, deg, scale.anchor_tol_deg);
        if (index) {
            anchored[static_cast<std::size_t>(*index)].push_back(&token);
        } else {
            leftovers.push_back(&token);
        }
    }
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        const Token* chosen = nullptr;
        const Token* fallback = nullptr;
        for (const Token* token : anchored[box_index]) {
            if (!fallback || token->min_score > fallback->min_score) {
                fallback = token;
            }
            if (token->gap_deg < scale.band_min_gap_deg ||
                token->gap_deg > scale.band_max_gap_deg || !token->size_ok ||
                token->value <= 0) {
                continue;
            }
            if (!chosen || token->min_score > chosen->min_score) {
                chosen = token;
            }
        }
        BoxPrinted& printed = chain.boxes[box_index];
        if (chosen) {
            printed.printed = chosen->value;
            printed.confidence = static_cast<float>(chosen->min_score);
        } else if (fallback) {
            printed.reason = describe_box_reason(*fallback, scale);
        }
    }

    // ② 首格：号印在 header 右缘而非小节线上（SystemCore 无 header 右缘证据），
    // 用"该格内最可信的合法号"作弱锚定；无法区分时保持 0（不硬猜）。
    if (!chain.boxes.empty() && chain.boxes.front().printed == 0) {
        const double cell_end =
            boxes.size() > 1 ? static_cast<double>(boxes[1].x)
                             : static_cast<double>(boxes[0].x1());
        const Token* chosen = nullptr;
        for (const Token* token : leftovers) {
            if (token->center_x < boxes[0].x + thresholds.printed.first_cell_inset_deg * deg ||
                token->center_x >= cell_end) {
                continue;
            }
            if (token->gap_deg < scale.band_min_gap_deg ||
                token->gap_deg > scale.band_max_gap_deg || !token->size_ok ||
                token->value <= 0) {
                continue;
            }
            if (!chosen || token->min_score > chosen->min_score) {
                chosen = token;
            }
        }
        if (chosen) {
            chain.boxes.front().printed = chosen->value;
            chain.boxes.front().confidence = static_cast<float>(chosen->min_score);
        }
    }

    return tokens;
}

}  // namespace aiaomr::skeleton::detail::printed
