#include "chain.hpp"

#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

// 号行 token 化：搜索带内候选字形过滤/合并、局部阈值与粘连拆字，最后逐字读模板。

namespace aiaomr::skeleton::detail::printed {

std::optional<int> parse_decimal(std::string_view digits) {
    if (digits.empty()) {
        return std::nullopt;
    }
    int value = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (error != std::errc{} || end != digits.data() + digits.size()) {
        return std::nullopt;
    }
    return value;
}

namespace {

// 拆字列墨谷判据的几何下限：太小的连通域不可能是两位数。

// 号行搜索带（页面坐标）：上方宽搜带 + 所有格子的横向范围。
struct NumberBand {
    int y0{0};
    int y1{0};
    int x0{0};
    int x1{0};
};

// 深/浅灰数字候选：先按字号/长宽比/面积/合并规则过滤并并成 token，再逐字读模板。
// 页级 cut 与局部阈值两路都走同一套门槛，保证“放宽灰度”不会顺带放宽几何。
std::vector<Token> tokens_from_glyphs(std::vector<Glyph> candidates, double deg, double staff_top,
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
            const bool same_height = std::abs(glyph.rect.height - anchor.rect.height) <=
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
        token.size_ok = static_cast<int>(token.glyphs.size()) <= kPrintedMaxDigits;
        bool all_read = true;
        std::string text;
        token.min_score = 1.0;
        token.min_margin = 1.0;
        for (const Glyph& glyph : token.glyphs) {
            const double height_deg = glyph.rect.height / deg;
            if (height_deg < scale.glyph_min_h_deg || height_deg > scale.glyph_max_h_deg) {
                token.size_ok = false;
            }
            const common::glyph_match::BinaryImageView view{glyph.mask.ptr<std::uint8_t>(),
                                                            glyph.mask.cols, glyph.mask.rows,
                                                            static_cast<int>(glyph.mask.step)};
            const std::uint8_t* gray_data =
                glyph.gray.empty() ? nullptr : glyph.gray.ptr<std::uint8_t>();
            const common::glyph_match::GrayImageView gray_view{
                gray_data, glyph.gray.cols, glyph.gray.rows,
                static_cast<int>(glyph.gray.step)};
            common::glyph_match::GlyphMatch match;
            if (const auto modeled =
                    common::glyph_match::classify_model_digit(gray_view, false)) {
                match = *modeled;
            } else {
                match = common::glyph_match::classify_printed_digit(view, scale.digit_accept,
                                                                    p.digit_margin);
            }
            if (std::getenv("AIAOMR_DEBUG_DIGIT_MODEL") != nullptr) {
                std::fprintf(stderr,
                             "[digit-model][printed] box=%d,%d,%d,%d backend=%d accepted=%d "
                             "digit=%d score=%.4f margin=%.4f\n",
                             glyph.rect.x, glyph.rect.y, glyph.rect.width, glyph.rect.height,
                             static_cast<int>(common::glyph_match::digit_model_backend()),
                             match.accepted ? 1 : 0, match.digit, match.score, match.margin);
            }
            token.digits.push_back(match.accepted ? match.digit : -1);
            if (!match.accepted) {
                all_read = false;
                token.min_score = 0.0;
                token.min_margin = 0.0;
                continue;
            }
            token.min_score = std::min(token.min_score, match.score);
            token.min_margin = std::min(token.min_margin, match.margin);
            text.push_back(static_cast<char>('0' + match.digit));
        }
        if (all_read && !text.empty() && !(text.size() > 1 && text.front() == '0')) {
            if (const auto value = parse_decimal(text); value.has_value()) {
                token.value = *value;
            } else {
                // 超出 int 范围：按不可读处理，避免异常越过层边界。
                token.min_score = 0.0;
                token.min_margin = 0.0;
            }
        }
    }
    return tokens;
}

// 号行搜索带的局部灰度阈值：视频缩放下号是浅灰（笔画灰度约 185–215），页级 cut
// 会让字形断裂或让相邻笔画粘连。带内几乎全是纸，所以用带均值减 offset 得到阈值，
// 只允许相对页级 cut 抬高（上限 local_cut_max_raise），并夹在参数区间内。
NumberBand number_band(const SystemCore& system, const std::vector<common::Rect>& boxes,
                       const SkeletonThresholds::Printed& p) {
    const double deg = system.deg;
    NumberBand band;
    band.y0 = static_cast<int>(std::lround(system.staff_lines.front() - p.search_max_deg * deg));
    band.y1 = static_cast<int>(std::lround(system.staff_lines.front() - p.search_min_deg * deg));
    band.x0 = static_cast<int>(std::lround(static_cast<double>(boxes.front().x) - 1.0 * deg));
    band.x1 = boxes.back().x1() + 1;
    return band;
}

std::vector<Glyph> component_glyphs_in_band(const Gray& gray, double cut, const NumberBand& band,
                                            const SystemCore& system) {
    return component_glyphs(gray, cut, band.y0, band.y1, band.x0, band.x1, system.staff_lines);
}

// 粘连两位数字在 aspect 过滤前拆成两个子字形；不拆的保持原样（随后按原规则过滤）。
// 仅在候选导出时启用（split_wide=true）：拆出的半字可能落进浅灰/文字高度带而被读数路径读到
// （实测把标题文字拆成 1111、把大号数字拆进 light 路径改读数），故生产读数路径不拆。
// 只拆高于正常印号字高带的大字形（排练号/大号数字），正常高度字形保持原样。
std::vector<Glyph> split_wide_digits(std::vector<Glyph> glyphs, double deg,
                                     const SkeletonThresholds::Printed& printed) {
    const double min_height_deg = printed.glyph_max_height_deg + 0.01;
    std::vector<Glyph> out;
    out.reserve(glyphs.size());
    for (Glyph& glyph : glyphs) {
        std::vector<Glyph> parts =
            split_touching_digits(glyph, deg, min_height_deg, printed.glyph_search_max_height_deg);
        if (parts.size() == 2) {
            out.push_back(std::move(parts[0]));
            out.push_back(std::move(parts[1]));
        } else {
            out.push_back(std::move(glyph));
        }
    }
    return out;
}

} // namespace

std::vector<Token> number_tokens_light(const Gray& gray, double cut, const SystemCore& system,
                                       const std::vector<common::Rect>& boxes,
                                       const SkeletonThresholds& thresholds) {
    std::vector<Token> tokens;
    if (boxes.empty() || system.staff_lines.empty() || gray.empty()) {
        return tokens;
    }
    const SkeletonThresholds::Printed& p = thresholds.printed;
    const NumberScale scale = number_scale(thresholds);
    const double deg = system.deg;
    const NumberBand band = number_band(system, boxes, p);
    const int y0 = std::clamp(band.y0, 0, gray.height);
    const int y1 = std::clamp(band.y1, 0, gray.height);
    const int x0 = std::clamp(band.x0, 0, gray.width);
    const int x1 = std::clamp(band.x1, 0, gray.width);
    if (y1 <= y0 || x1 <= x0) {
        return tokens;
    }
    // 号带内几乎全是纸：取 p90 作背景估计（深色音符/号只占小头）。
    std::array<std::size_t, 256> histogram{};
    std::size_t pixel_count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            ++histogram[gray.at(x, y)];
            ++pixel_count;
        }
    }
    const std::size_t target = pixel_count * 9 / 10;
    std::size_t accumulated = 0;
    int background = 255;
    for (int value = 0; value < 256; ++value) {
        accumulated += histogram[value];
        if (accumulated >= target) {
            background = value;
            break;
        }
    }
    // 抬高阈值才能读到浅灰号；抬得太少说明带内本来就没有可读号，放弃。
    const double local_cut = std::min(240.0, static_cast<double>(background) - 16.0);
    if (local_cut < cut + 8.0) {
        return tokens;
    }
    // V 浅灰号实测 20–21px：deg=17 时为 1.18–1.24deg，旧 1.20 上限会整 token 拒掉 21px 字形。
    // 上限取多小节计数大字最小字高（1.40deg）：低于它的字形不可能是计数大字，仍容得下 V 号；
    // 长宽比/面积/模板分/序号链门槛不变。
    NumberScale light_scale = scale;
    light_scale.glyph_min_h_deg = p.glyph_search_min_height_deg;
    light_scale.glyph_max_h_deg =
        std::max(scale.glyph_max_h_deg, thresholds.count.digit_min_height_deg);
    tokens = tokens_from_glyphs(component_glyphs_in_band(gray, local_cut, band, system), deg,
                                system.staff_lines.front(), light_scale, p);
    std::sort(tokens.begin(), tokens.end(), [](const Token& first, const Token& second) {
        return first.center_x < second.center_x;
    });
    return tokens;
}

std::vector<Token> number_tokens(const Gray& gray, double cut, const SystemCore& system,
                                 const std::vector<common::Rect>& boxes,
                                 const SkeletonThresholds& thresholds, bool split_wide) {
    std::vector<Token> tokens;
    if (boxes.empty() || system.staff_lines.empty()) {
        return tokens;
    }
    const SkeletonThresholds::Printed& p = thresholds.printed;
    const NumberScale scale = number_scale(thresholds);
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const NumberBand band = number_band(system, boxes, p);

    // 页级 cut 的 token 就是现有行为：所有已读出的号走这一路，保证读数不被替换。
    // split_wide 只由训练候选导出打开；读数路径（含 light 兜底）不拆，避免改变识别结果。
    std::vector<Glyph> glyphs = component_glyphs_in_band(gray, cut, band, system);
    if (split_wide) {
        glyphs = split_wide_digits(std::move(glyphs), deg, p);
    }
    tokens = tokens_from_glyphs(std::move(glyphs), deg, staff_top, scale, p);
    std::sort(tokens.begin(), tokens.end(), [](const Token& first, const Token& second) {
        return first.center_x < second.center_x;
    });
    return tokens;
}

} // namespace aiaomr::skeleton::detail::printed
