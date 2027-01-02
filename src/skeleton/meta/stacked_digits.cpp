#include "meta_internal.hpp"

#include "../system/timesig_digits.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

// 拍号上下叠放数字的读取：BandInkProfile 建一次行/列墨迹投影；半区宽度与墨迹包围盒、
// 列 run、最空列切点都从投影查询；数字 canvas 只按紧包围盒取像素后交给模板匹配。
// 候选分割行只跳过“与上一分割墨集相同”的空行等价类，结果与逐行枚举逐位一致。

namespace aiaomr::skeleton::detail {
namespace {

const int kWordBits = 64;

// 位图在局部行区间 [begin, end) 内是否有 1。
bool bits_any(const std::uint64_t* bits, int begin, int end) {
    if (begin >= end) {
        return false;
    }
    const int first_word = begin / kWordBits;
    const int last_word = (end - 1) / kWordBits;
    for (int word = first_word; word <= last_word; ++word) {
        const int word_begin = word * kWordBits;
        const int lo = std::max(begin, word_begin) - word_begin;
        const int hi = std::min(end, word_begin + kWordBits) - word_begin;
        const std::uint64_t upper =
            hi == kWordBits ? ~std::uint64_t{0} : ((std::uint64_t{1} << hi) - 1);
        const std::uint64_t lower = lo == 0 ? 0 : ((std::uint64_t{1} << lo) - 1);
        if ((bits[word] & (upper & ~lower)) != 0) {
            return true;
        }
    }
    return false;
}

int bits_count(const std::uint64_t* bits, int begin, int end) {
    if (begin >= end) {
        return 0;
    }
    const int first_word = begin / kWordBits;
    const int last_word = (end - 1) / kWordBits;
    int count = 0;
    for (int word = first_word; word <= last_word; ++word) {
        const int word_begin = word * kWordBits;
        const int lo = std::max(begin, word_begin) - word_begin;
        const int hi = std::min(end, word_begin + kWordBits) - word_begin;
        const std::uint64_t upper =
            hi == kWordBits ? ~std::uint64_t{0} : ((std::uint64_t{1} << hi) - 1);
        const std::uint64_t lower = lo == 0 ? 0 : ((std::uint64_t{1} << lo) - 1);
        count += static_cast<int>(std::popcount(bits[word] & (upper & ~lower)));
    }
    return count;
}

// 在带内取 [x0,x1)×[y0,y1) 的墨迹紧包围盒，等比归一化成 16x24 数字画布；无墨返回 nullopt。
// 墨迹 bbox 取自 BandInkProfile，像素只按 bbox 读取一次（原实现每试一个半区都全范围扫两遍）。
std::optional<GlyphCanvas> digit_canvas(const InkBand& band, const BandInkProfile& profile, int x0,
                                        int x1, int y0, int y1) {
    const std::optional<BandInkProfile::BBox> box = profile.ink_bbox(x0, x1 - 1, y0, y1);
    if (!box.has_value()) {
        return std::nullopt;
    }
    const int width = box->right - box->left + 1;
    const int height = box->bottom - box->top + 1;
    std::vector<std::uint8_t> bits;
    bits.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int row = box->top; row <= box->bottom; ++row) {
        for (int column = box->left; column <= box->right; ++column) {
            bits.push_back(band.at_without_line_rows(column, row));
        }
    }
    return normalize_mask(bits, width, height);
}

bool half_width_ok(const BandInkProfile& profile, const HeaderItem& item, int y_begin, int y_end,
                   double deg, const SkeletonThresholds& thresholds) {
    const std::optional<BandInkProfile::BBox> box =
        profile.ink_bbox(item.run.x0, item.run.x1, y_begin, y_end);
    if (!box.has_value()) {
        return false;
    }
    return static_cast<double>(box->right - box->left + 1) / deg >=
           thresholds.header.timesig_half_min_width_deg;
}

// 一个半区内可能是多位数（如 12/8）：按列间隙拆成 1–2 个数字再拼成整数。
// 列 run 与最空列切点都查询投影（只数该列墨迹像素），不再对每个半区逐像素重扫。
std::optional<std::pair<int, double>> match_number_in_band(const InkBand& band,
                                                           const BandInkProfile& profile, int x0,
                                                           int x1, int y0, int y1, double deg,
                                                           const SkeletonThresholds& thresholds) {
    std::vector<std::pair<int, int>> runs = profile.column_runs(x0, x1, y0, y1);
    // 每个数字 run 也是数字级宽块：至少与数字半区同宽（timesig_half_min_width_deg）。plan_b
    // sys1 真 “1” 右侧的 1px 竖线碎片会把一个 1 拆成两个 run、读成 11/4；滤掉窄 run 后
    // 只剩真数字（P0 实测：旧接受读的贡献 run 最窄 1.15deg，0.45 余量充足）。
    const double min_run_deg = thresholds.header.timesig_half_min_width_deg;
    const auto drop_narrow_runs = [&]() {
        runs.erase(std::remove_if(runs.begin(), runs.end(),
                                  [&](const std::pair<int, int>& run) {
                                      return static_cast<double>(run.second - run.first + 1) / deg <
                                             min_run_deg;
                                  }),
                   runs.end());
    };
    drop_narrow_runs();
    if (runs.size() == 1) {
        const int width = x1 - x0 + 1;
        const bool wide = width >= static_cast<int>(std::lround(1.3 * deg));
        if (wide) {
            // 先按单个数字试一次（宽的单个数字可能只是字宽，不是多位数）。
            const auto whole_canvas = digit_canvas(band, profile, x0, x1 + 1, y0, y1);
            if (whole_canvas) {
                const auto whole_digit = match_timesig_canvas(*whole_canvas, thresholds);
                if (whole_digit.first.has_value()) {
                    return std::make_pair(*whole_digit.first, whole_digit.second);
                }
            }
            // 多位数可能笔画相连、没有完整空白列：取中部墨量最少的列当切点。
            const int margin = std::max(1, width / 5);
            int split_col = -1;
            int best_ink = std::numeric_limits<int>::max();
            for (int x = x0 + margin; x <= x1 - margin; ++x) {
                const int ink = profile.ink_count_in_rows(x, y0, y1);
                if (ink < best_ink) {
                    best_ink = ink;
                    split_col = x;
                }
            }
            if (split_col > x0 && split_col < x1) {
                runs.clear();
                runs.emplace_back(x0, split_col - 1);
                runs.emplace_back(split_col + 1, x1);
                drop_narrow_runs();
            }
        }
    }
    if (runs.empty() || runs.size() > 2) {
        return std::nullopt;
    }
    int value = 0;
    double confidence = 1.0;
    for (const auto& [run_x0, run_x1] : runs) {
        const auto canvas = digit_canvas(band, profile, run_x0, run_x1 + 1, y0, y1);
        if (!canvas) {
            return std::nullopt;
        }
        const auto digit = match_timesig_canvas(*canvas, thresholds);
        if (!digit.first.has_value()) {
            return std::nullopt;
        }
        value = value * 10 + *digit.first;
        confidence = std::min(confidence, digit.second);
    }
    return std::make_pair(value, confidence);
}

// 按给定（band 局部）分割行 middle 读上下两半：top=[glyph_top, middle)，bottom=[middle+1,
// glyph_bottom+1)（分割行本身不属于任一区）。
TimesigGlyph read_stacked_glyph(const InkBand& band, const BandInkProfile& profile,
                                const HeaderItem& item, int middle, double deg,
                                const SkeletonThresholds& thresholds) {
    TimesigGlyph glyph;
    const int glyph_top = item.glyph_top >= 0 ? item.glyph_top : item.run.top;
    const int glyph_bottom = item.glyph_bottom >= 0 ? item.glyph_bottom : item.run.bottom;
    const int top_y1 = std::min(glyph_bottom + 1, middle);
    const int bottom_y0 = std::max(glyph_top, middle + 1);
    // CP5-B：上下半片各自须是“数字级”宽块（真 4/4/2/4 数字半片约 0.8–1.1deg；符干半片
    // 只有 ~0.13deg），两侧宽度都过门才继续读数字模板。
    if (!half_width_ok(profile, item, glyph_top, top_y1, deg, thresholds) ||
        !half_width_ok(profile, item, bottom_y0, glyph_bottom + 1, deg, thresholds)) {
        return glyph;
    }
    const auto top_digit = match_number_in_band(band, profile, item.run.x0, item.run.x1, glyph_top,
                                                top_y1, deg, thresholds);
    if (!top_digit.has_value()) {
        return glyph;
    }
    const auto bottom_digit = match_number_in_band(band, profile, item.run.x0, item.run.x1,
                                                   bottom_y0, glyph_bottom + 1, deg, thresholds);
    if (!bottom_digit.has_value()) {
        return glyph;
    }
    glyph.digits_ok = true;
    glyph.beats = top_digit->first;
    glyph.beat_type = bottom_digit->first;
    glyph.confidence = std::min(top_digit->second, bottom_digit->second);
    // 合理性闸：拍号分母只可能是 2/4/8/16/32，分子 1–32；否则是噪声字形误配。
    const bool denominator_ok = glyph.beat_type == 2 || glyph.beat_type == 4 ||
                                glyph.beat_type == 8 || glyph.beat_type == 16 ||
                                glyph.beat_type == 32;
    if (!denominator_ok || glyph.beats < 1 || glyph.beats > 32) {
        glyph.digits_ok = false;
        glyph.beats = 0;
        glyph.beat_type = 0;
        glyph.confidence = 0.0;
    }
    return glyph;
}

} // namespace

BandInkProfile::BandInkProfile(const InkBand& band, int x0, int x1, int y0, int y1) {
    x0_ = std::clamp(x0, 0, std::max(0, band.width - 1));
    x1_ = std::clamp(x1, 0, std::max(0, band.width - 1));
    y0_ = std::clamp(y0, 0, band.height);
    const int y_end = std::clamp(y1, y0_, band.height);
    rows_ = y_end - y0_;
    if (x1_ < x0_ || rows_ <= 0) {
        x1_ = x0_ - 1;
        return;
    }
    words_ = (rows_ + kWordBits - 1) / kWordBits;
    const std::size_t column_words =
        static_cast<std::size_t>(x1_ - x0_ + 1) * static_cast<std::size_t>(words_);
    columns_.assign(column_words, 0);
    row_mask_.assign(static_cast<std::size_t>(words_), 0);
    for (int x = x0_; x <= x1_; ++x) {
        std::uint64_t* column =
            columns_.data() + static_cast<std::size_t>(x - x0_) * static_cast<std::size_t>(words_);
        for (int row = 0; row < rows_; ++row) {
            if (band.at_without_line_rows(x, y0_ + row) == 0) {
                continue;
            }
            const std::uint64_t bit = std::uint64_t{1} << (row % kWordBits);
            column[row / kWordBits] |= bit;
            row_mask_[static_cast<std::size_t>(row / kWordBits)] |= bit;
        }
    }
}

bool BandInkProfile::column_has_ink_in_rows(int x, int row_begin, int row_end) const {
    if (x < x0_ || x > x1_ || rows_ <= 0) {
        return false;
    }
    const int begin = std::max(row_begin, y0_) - y0_;
    const int end = std::min(row_end, y0_ + rows_) - y0_;
    if (begin >= end) {
        return false;
    }
    const std::uint64_t* column =
        columns_.data() + static_cast<std::size_t>(x - x0_) * static_cast<std::size_t>(words_);
    return bits_any(column, begin, end);
}

bool BandInkProfile::row_has_ink(int row) const {
    if (row < y0_ || row >= y0_ + rows_) {
        return false;
    }
    const int local = row - y0_;
    return ((row_mask_[static_cast<std::size_t>(local / kWordBits)] >> (local % kWordBits)) & 1U) !=
           0;
}

int BandInkProfile::ink_count_in_rows(int x, int row_begin, int row_end) const {
    if (x < x0_ || x > x1_ || rows_ <= 0) {
        return 0;
    }
    const int begin = std::max(row_begin, y0_) - y0_;
    const int end = std::min(row_end, y0_ + rows_) - y0_;
    if (begin >= end) {
        return 0;
    }
    const std::uint64_t* column =
        columns_.data() + static_cast<std::size_t>(x - x0_) * static_cast<std::size_t>(words_);
    return bits_count(column, begin, end);
}

std::optional<BandInkProfile::BBox> BandInkProfile::ink_bbox(int x_begin, int x_end, int row_begin,
                                                             int row_end) const {
    if (x1_ < x0_ || rows_ <= 0) {
        return std::nullopt;
    }
    const int xb = std::max(x_begin, x0_);
    const int xe = std::min(x_end, x1_);
    const int rb = std::max(row_begin, y0_);
    const int re = std::min(row_end, y0_ + rows_);
    if (xb > xe || rb >= re) {
        return std::nullopt;
    }
    const int local_begin = rb - y0_;
    const int local_end = re - y0_;
    int left = -1;
    int right = -1;
    std::vector<std::uint64_t> aggregate(static_cast<std::size_t>(words_), 0);
    for (int x = xb; x <= xe; ++x) {
        const std::uint64_t* column =
            columns_.data() + static_cast<std::size_t>(x - x0_) * static_cast<std::size_t>(words_);
        if (!bits_any(column, local_begin, local_end)) {
            continue;
        }
        if (left < 0) {
            left = x;
        }
        right = x;
        for (int word = 0; word < words_; ++word) {
            aggregate[static_cast<std::size_t>(word)] |= column[word];
        }
    }
    if (left < 0) {
        return std::nullopt;
    }
    BBox box;
    box.left = left;
    box.right = right;
    box.top = -1;
    box.bottom = -1;
    for (int row = local_begin; row < local_end; ++row) {
        if (((aggregate[static_cast<std::size_t>(row / kWordBits)] >> (row % kWordBits)) & 1U) ==
            0) {
            continue;
        }
        if (box.top < 0) {
            box.top = y0_ + row;
        }
        box.bottom = y0_ + row;
    }
    if (box.top < 0) {
        return std::nullopt;
    }
    return box;
}

std::vector<std::pair<int, int>> BandInkProfile::column_runs(int x_begin, int x_end, int row_begin,
                                                             int row_end) const {
    std::vector<std::pair<int, int>> runs;
    if (x1_ < x0_ || rows_ <= 0) {
        return runs;
    }
    const int xb = std::max(x_begin, x0_);
    const int xe = std::min(x_end, x1_);
    int start = -1;
    int last = -1;
    for (int x = xb; x <= xe; ++x) {
        if (column_has_ink_in_rows(x, row_begin, row_end)) {
            if (start < 0) {
                start = x;
            }
            last = x;
        } else if (start >= 0) {
            runs.emplace_back(start, last);
            start = -1;
        }
    }
    if (start >= 0) {
        runs.emplace_back(start, last);
    }
    return runs;
}

TimesigGlyph read_timesig_glyph(const InkBand& band, const HeaderItem& item, int staff_middle_y,
                                double deg, const SkeletonThresholds& thresholds, int split_abs_y) {
    const BandInkProfile profile(band, item.run.x0, item.run.x1, 0, band.height);
    const int middle = (split_abs_y >= 0 ? split_abs_y : staff_middle_y) - band.origin_y;
    return read_stacked_glyph(band, profile, item, middle, deg, thresholds);
}

std::optional<TimesigGlyph> read_stacked_timesig(const InkBand& band, const HeaderItem& item,
                                                 double deg, const SkeletonThresholds& thresholds) {
    if (!item.split) {
        return std::nullopt;
    }
    const BandInkProfile profile(band, item.run.x0, item.run.x1, 0, band.height);
    std::optional<TimesigGlyph> best;
    // 拍号用旧整行擦口径的 glyph 纵向范围（item.run 已收窄为最长连续字形段，不能当拍号全高）。
    const int glyph_top = item.glyph_top >= 0 ? item.glyph_top : item.run.top;
    const int glyph_bottom = item.glyph_bottom >= 0 ? item.glyph_bottom : item.run.bottom;
    for (int split = glyph_top + 1; split <= glyph_bottom; ++split) {
        // 分割 s 的上下半区是 [glyph_top, s-1] / [s+1, glyph_bottom]（s 本身不属于任一区），
        // 因此 s 与 s-1 的结果只在越过 row s-1（进上半区）与 row s（出下半区）时变化：两行在
        // 列区间都无墨时两者墨集完全相同 → 结果相同。跳过只保留每个等价类的最小 s
        // 作为代表，保持升序与严格 > 的置信度选择不变。
        if (split > glyph_top + 1 && !profile.row_has_ink(split - 1) &&
            !profile.row_has_ink(split)) {
            continue;
        }
        const TimesigGlyph glyph = read_stacked_glyph(band, profile, item, split, deg, thresholds);
        if (!glyph.digits_ok || glyph.confidence < thresholds.header.change_digit_accept) {
            continue;
        }
        if (!best.has_value() || glyph.confidence > best->confidence) {
            best = glyph;
        }
    }
    return best;
}

} // namespace aiaomr::skeleton::detail
