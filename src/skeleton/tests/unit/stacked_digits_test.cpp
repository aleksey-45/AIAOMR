// StackedDigitBand 回归：BandInkProfile 投影与逐像素扫描等价；空行分割等价类剪枝下的
// read_stacked_timesig 与逐行全枚举 read_timesig_glyph 的“最佳字形”逐字段一致。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "aiaomr/skeleton/api.hpp"
#include "../../meta/meta_internal.hpp"
#include "../../meta/stacked_digits.hpp"
#include "../../system/common.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

constexpr int kBandOriginX = 100;
constexpr int kBandOriginY = 200;
constexpr double kDeg = 16.0;
constexpr std::uint8_t kInk = 1;

struct DigitStamp {
    int width{0};
    int height{0};
    std::vector<std::uint8_t> bits;
};

// 用拍号数字模板画一个数字：模板墨迹 bbox 最近邻映射到 target_w×target_h，裁掉空白列。
DigitStamp stamp_digit(const detail::GlyphCanvas& canvas, int target_w, int target_h) {
    int sx0 = detail::GlyphCanvas::kWidth;
    int sy0 = detail::GlyphCanvas::kHeight;
    int sx1 = -1;
    int sy1 = -1;
    for (int row = 0; row < detail::GlyphCanvas::kHeight; ++row) {
        for (int column = 0; column < detail::GlyphCanvas::kWidth; ++column) {
            if (canvas.values[static_cast<std::size_t>(row) * detail::GlyphCanvas::kWidth +
                              static_cast<std::size_t>(column)] < 0.5f) {
                continue;
            }
            sx0 = std::min(sx0, column);
            sx1 = std::max(sx1, column);
            sy0 = std::min(sy0, row);
            sy1 = std::max(sy1, row);
        }
    }
    REQUIRE(sx1 >= sx0);
    REQUIRE(sy1 >= sy0);
    const int src_w = sx1 - sx0 + 1;
    const int src_h = sy1 - sy0 + 1;
    std::vector<std::uint8_t> bits(static_cast<std::size_t>(target_w) * target_h, 0);
    int left = target_w;
    int right = -1;
    for (int row = 0; row < target_h; ++row) {
        for (int column = 0; column < target_w; ++column) {
            const int src_column = sx0 + std::min(src_w - 1, column * src_w / target_w);
            const int src_row = sy0 + std::min(src_h - 1, row * src_h / target_h);
            if (canvas.values[static_cast<std::size_t>(src_row) * detail::GlyphCanvas::kWidth +
                              static_cast<std::size_t>(src_column)] < 0.5f) {
                continue;
            }
            bits[static_cast<std::size_t>(row) * target_w + column] = kInk;
            left = std::min(left, column);
            right = std::max(right, column);
        }
    }
    REQUIRE(right >= left);
    DigitStamp out;
    out.width = right - left + 1;
    out.height = target_h;
    out.bits.assign(static_cast<std::size_t>(out.width) * out.height, 0);
    for (int row = 0; row < target_h; ++row) {
        for (int column = 0; column < out.width; ++column) {
            out.bits[static_cast<std::size_t>(row) * out.width + column] =
                bits[static_cast<std::size_t>(row) * target_w + left + column];
        }
    }
    return out;
}

// 上下叠放两个相同数字（4/4），中间留 gap_rows 空行；带内无谱线/擦除信息。
detail::InkBand make_stacked_band(const DigitStamp& digit, int gap_rows) {
    detail::InkBand band;
    band.origin_x = kBandOriginX;
    band.origin_y = kBandOriginY;
    band.width = digit.width;
    band.height = digit.height * 2 + gap_rows;
    band.bits.assign(static_cast<std::size_t>(band.width) * static_cast<std::size_t>(band.height),
                     0);
    for (int row = 0; row < digit.height; ++row) {
        for (int column = 0; column < digit.width; ++column) {
            const std::uint8_t ink =
                digit.bits[static_cast<std::size_t>(row) * digit.width + column];
            band.bits[static_cast<std::size_t>(row) * band.width + column] = ink;
            band.bits[static_cast<std::size_t>(digit.height + gap_rows + row) * band.width +
                      column] = ink;
        }
    }
    return band;
}

detail::HeaderItem make_item(const detail::InkBand& band) {
    detail::HeaderItem item;
    item.run = detail::ColumnRun{0, band.width - 1, 0, band.height - 1};
    item.abs_x0 = band.origin_x;
    item.abs_x1 = band.origin_x + band.width - 1;
    item.glyph_top = 0;
    item.glyph_bottom = band.height - 1;
    item.split = true;
    return item;
}

// 旧口径：逐行枚举所有分割行，按升序、严格 > 取首个最高置信度（与重构前 fallback 相同）。
std::optional<detail::TimesigGlyph>
exhaustive_best(const detail::InkBand& band, const detail::HeaderItem& item, double deg,
                const skeleton::SkeletonThresholds& thresholds) {
    std::optional<detail::TimesigGlyph> best;
    for (int split = item.run.top + 1; split <= item.run.bottom; ++split) {
        const detail::TimesigGlyph glyph =
            detail::read_timesig_glyph(band, item, 0, deg, thresholds, band.origin_y + split);
        if (!glyph.digits_ok || glyph.confidence < thresholds.header.change_digit_accept) {
            continue;
        }
        if (!best.has_value() || glyph.confidence > best->confidence) {
            best = glyph;
        }
    }
    return best;
}

void check_same_best(const detail::InkBand& band, const detail::HeaderItem& item, double deg,
                     const skeleton::SkeletonThresholds& thresholds) {
    const std::optional<detail::TimesigGlyph> expected =
        exhaustive_best(band, item, deg, thresholds);
    const std::optional<detail::TimesigGlyph> actual =
        detail::read_stacked_timesig(band, item, deg, thresholds);
    REQUIRE(expected.has_value() == actual.has_value());
    if (!expected.has_value()) {
        return;
    }
    CHECK(actual->digits_ok == expected->digits_ok);
    CHECK(actual->beats == expected->beats);
    CHECK(actual->beat_type == expected->beat_type);
    CHECK(actual->confidence == expected->confidence);
}

} // namespace

TEST_CASE("band ink profile: projection equals direct scans", "[skeleton][stacked-digits]") {
    std::mt19937 rng(20261226);
    for (int trial = 0; trial < 200; ++trial) {
        const int width = 3 + static_cast<int>(rng() % 20);
        const int height = 2 + static_cast<int>(rng() % 50);
        detail::InkBand band;
        band.origin_x = 7;
        band.origin_y = 11;
        band.width = width;
        band.height = height;
        band.bits.assign(static_cast<std::size_t>(width) * height, 0);
        for (std::uint8_t& bit : band.bits) {
            bit = (rng() % 100) < 35 ? kInk : 0;
        }
        const int x0 = static_cast<int>(rng() % width);
        const int x1 = x0 + static_cast<int>(rng() % (width - x0));
        const detail::BandInkProfile profile(band, x0, x1, 0, height);
        // ink_bbox / column_runs / row_has_ink / ink_count_in_rows 对比逐像素口径。
        for (int q = 0; q < 6; ++q) {
            const int xb = x0 + static_cast<int>(rng() % (x1 - x0 + 1));
            const int xe = xb + static_cast<int>(rng() % (x1 - xb + 1));
            const int rb = static_cast<int>(rng() % height);
            const int re = rb + 1 + static_cast<int>(rng() % (height - rb));
            int left = width;
            int right = -1;
            int top = height;
            int bottom = -1;
            for (int row = rb; row < re; ++row) {
                for (int column = xb; column <= xe; ++column) {
                    if (band.at_without_line_rows(column, row) == 0) {
                        continue;
                    }
                    left = std::min(left, column);
                    right = std::max(right, column);
                    top = std::min(top, row);
                    bottom = std::max(bottom, row);
                }
            }
            const std::optional<detail::BandInkProfile::BBox> box =
                profile.ink_bbox(xb, xe, rb, re);
            const bool bbox_ok =
                right < left ? !box.has_value()
                             : (box.has_value() && box->left == left && box->right == right &&
                                box->top == top && box->bottom == bottom);
            CHECK(bbox_ok);
            std::vector<std::pair<int, int>> runs;
            for (int column = xb; column <= xe; ++column) {
                bool ink = false;
                for (int row = rb; row < re; ++row) {
                    ink = ink || band.at_without_line_rows(column, row) != 0;
                }
                if (!ink) {
                    continue;
                }
                if (!runs.empty() && runs.back().second == column - 1) {
                    runs.back().second = column;
                } else {
                    runs.emplace_back(column, column);
                }
            }
            CHECK(profile.column_runs(xb, xe, rb, re) == runs);
            bool rows_ok = true;
            for (int row = 0; row < height; ++row) {
                bool any = false;
                for (int column = x0; column <= x1; ++column) {
                    any = any || band.at_without_line_rows(column, row) != 0;
                }
                rows_ok = rows_ok && (profile.row_has_ink(row) == any);
            }
            CHECK(rows_ok);
            bool counts_ok = true;
            for (int column = xb; column <= xe; ++column) {
                int count = 0;
                for (int row = rb; row < re; ++row) {
                    count += band.at_without_line_rows(column, row) != 0 ? 1 : 0;
                }
                counts_ok = counts_ok && (profile.ink_count_in_rows(column, rb, re) == count);
            }
            CHECK(counts_ok);
        }
    }
}

TEST_CASE("stacked digits: blank-gap splits match exhaustive split enumeration",
          "[skeleton][stacked-digits]") {
    const detail::GlyphCanvas four = detail::digit_templates().beat_type[1];
    const DigitStamp digit = stamp_digit(four, 24, 27);
    const skeleton::SkeletonThresholds thresholds;
    for (const int gap : {1, 2, 3, 4, 6, 8, 12}) {
        const detail::InkBand band = make_stacked_band(digit, gap);
        const detail::HeaderItem item = make_item(band);
        INFO("gap=" << gap);
        const std::optional<detail::TimesigGlyph> best =
            detail::read_stacked_timesig(band, item, kDeg, thresholds);
        REQUIRE(best.has_value());
        CHECK(best->beats == 4);
        CHECK(best->beat_type == 4);
        CHECK(best->digits_ok);
        check_same_best(band, item, kDeg, thresholds);
    }
}

TEST_CASE("stacked digits: pruning matches exhaustive on perturbed row patterns",
          "[skeleton][stacked-digits]") {
    const detail::GlyphCanvas four = detail::digit_templates().beat_type[1];
    const DigitStamp digit = stamp_digit(four, 24, 27);
    const skeleton::SkeletonThresholds thresholds;
    std::mt19937 rng(424242);
    for (int trial = 0; trial < 60; ++trial) {
        detail::InkBand band = make_stacked_band(digit, 6);
        // 随机整行清空 + 随机在空行补零星墨点：制造空行段与“半读”字形，覆盖等价类边界。
        for (int row = 0; row < band.height; ++row) {
            const bool clear = (rng() % 100) < 18;
            const bool salt = (rng() % 100) < 10;
            for (int column = 0; column < band.width; ++column) {
                std::uint8_t& bit = band.bits[static_cast<std::size_t>(row) * band.width + column];
                if (clear) {
                    bit = 0;
                } else if (salt && (rng() % 100) < 20) {
                    bit = kInk;
                }
            }
        }
        const detail::HeaderItem item = make_item(band);
        INFO("trial=" << trial);
        check_same_best(band, item, kDeg, thresholds);
    }
}

TEST_CASE("stacked digits: line-geometry rows are blank for both readers",
          "[skeleton][stacked-digits]") {
    const detail::GlyphCanvas four = detail::digit_templates().beat_type[1];
    const DigitStamp digit = stamp_digit(four, 24, 27);
    const skeleton::SkeletonThresholds thresholds;
    detail::InkBand band = make_stacked_band(digit, 5);
    // 把中间一行标成线带几何行（at_without_line_rows 视为 0）→ 两个读取口径仍一致。
    band.line_spans = {detail::LineInkSpan{10, 10}};
    const detail::HeaderItem item = make_item(band);
    check_same_best(band, item, kDeg, thresholds);
    // 单点分割读取（split_abs_y 指定分割行）与模块内部同一 middle 读法一致。
    for (const int split : {10, 27, 32}) {
        const detail::TimesigGlyph glyph =
            detail::read_timesig_glyph(band, item, 0, kDeg, thresholds, band.origin_y + split);
        const detail::TimesigGlyph other =
            detail::read_timesig_glyph(band, item, band.origin_y + split, kDeg, thresholds);
        CHECK(glyph.digits_ok == other.digits_ok);
        CHECK(glyph.beats == other.beats);
        CHECK(glyph.beat_type == other.beat_type);
        CHECK(glyph.confidence == other.confidence);
    }
}
