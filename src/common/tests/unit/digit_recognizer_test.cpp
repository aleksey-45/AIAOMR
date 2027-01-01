// 印刷数字单字识别公共契约：统一 GlyphMatch 的 scores 暴露原始类余弦分（禁用类 -inf），
// 5/6、6/8 特判只在 digit/score/margin/accepted 上生效；印刷号三变体匹配与计数大字孔洞门
// 保持原判据不变量。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <vector>

#include "aiaomr/common/glyph_match/glyph_match.hpp"

namespace gm = aiaomr::common::glyph_match;

namespace {

std::vector<std::uint8_t> mask_from_bitmap(int digit) {
    std::vector<std::uint8_t> mask(gm::kDigitCanvasPixels, 0);
    const auto& bits = gm::digit_bitmap(digit);
    for (std::size_t index = 0; index < bits.size(); ++index) {
        mask[index] = bits[index] != 0 ? 255 : 0;
    }
    return mask;
}

std::vector<std::uint8_t> gray_from_mask(const std::vector<std::uint8_t>& mask) {
    std::vector<std::uint8_t> gray(mask.size(), 255);
    for (std::size_t index = 0; index < mask.size(); ++index) {
        if (mask[index] != 0) {
            gray[index] = 0;
        }
    }
    return gray;
}

int argmax_scores(const std::array<double, gm::kDigitClassCount>& scores) {
    int best = 0;
    for (int digit = 1; digit < gm::kDigitClassCount; ++digit) {
        if (scores[static_cast<std::size_t>(digit)] > scores[static_cast<std::size_t>(best)]) {
            best = digit;
        }
    }
    return best;
}

} // namespace

TEST_CASE("digit recognizer: TAB 分类器 scores 暴露原始 11 维类分，禁用 X 为 -inf",
          "[common][glyph_match][digits]") {
    const std::vector<std::uint8_t> mask = mask_from_bitmap(3);
    const gm::GlyphClassifier classifier;
    const gm::GlyphMatch match =
        classifier.classify(mask, gm::kDigitCanvasWidth, gm::kDigitCanvasHeight, 0.75, 0.02, false);
    CHECK(match.scores[10] == -std::numeric_limits<double>::infinity());
    CHECK(argmax_scores(match.scores) != 10);
    for (int digit = 0; digit < 10; ++digit) {
        CHECK(std::isfinite(match.scores[static_cast<std::size_t>(digit)]));
    }
    // 清晰的 3 不触发 5/6、6/8 特判：原始分数 argmax 就是最终 digit，最高分等于 match.score。
    CHECK(match.digit == 3);
    CHECK(match.accepted);
    CHECK(argmax_scores(match.scores) == match.digit);
    CHECK(match.scores[static_cast<std::size_t>(match.digit)] == Catch::Approx(match.score));
}

TEST_CASE("digit recognizer: allow_mute=true 时 X 有原始分数但不抢清晰数字",
          "[common][glyph_match][digits]") {
    const std::vector<std::uint8_t> mask = mask_from_bitmap(3);
    const gm::GlyphClassifier classifier;
    const gm::GlyphMatch digit_only =
        classifier.classify(mask, gm::kDigitCanvasWidth, gm::kDigitCanvasHeight, 0.75, 0.02, false);
    const gm::GlyphMatch with_mute =
        classifier.classify(mask, gm::kDigitCanvasWidth, gm::kDigitCanvasHeight, 0.75, 0.02, true);
    for (int digit = 0; digit < 10; ++digit) {
        CHECK(with_mute.scores[static_cast<std::size_t>(digit)] ==
              Catch::Approx(digit_only.scores[static_cast<std::size_t>(digit)]));
    }
    CHECK(std::isfinite(with_mute.scores[10]));
    CHECK(with_mute.digit == 3);
    CHECK(argmax_scores(with_mute.scores) == 3);
}

TEST_CASE("digit recognizer: 印刷号三变体匹配的 margin 等于 scores 前两名之差",
          "[common][glyph_match][digits]") {
    const std::vector<std::uint8_t> mask = mask_from_bitmap(0);
    const gm::BinaryImageView view{mask.data(), gm::kDigitCanvasWidth, gm::kDigitCanvasHeight,
                                   gm::kDigitCanvasWidth};
    const gm::GlyphMatch match = gm::classify_printed_digit(view, 0.0, 0.0);
    CHECK(match.digit == 0);
    CHECK(match.accepted);
    CHECK(match.scores[10] == -std::numeric_limits<double>::infinity());
    std::array<double, 10> ranked{};
    for (int digit = 0; digit < 10; ++digit) {
        ranked[static_cast<std::size_t>(digit)] = match.scores[static_cast<std::size_t>(digit)];
    }
    std::sort(ranked.begin(), ranked.end(), std::greater<double>());
    CHECK(ranked[1] > 0.0);
    CHECK(ranked[0] == Catch::Approx(match.score));
    CHECK(match.margin == Catch::Approx(ranked[0] - ranked[1]));
    CHECK(argmax_scores(match.scores) == match.digit);
}

TEST_CASE("digit recognizer: 计数大字遵守孔洞先验与 digit>=1 接受门",
          "[common][glyph_match][digits]") {
    const std::vector<std::uint8_t> mask = mask_from_bitmap(0);
    const std::vector<std::uint8_t> gray = gray_from_mask(mask);
    const gm::BinaryImageView mask_view{mask.data(), gm::kDigitCanvasWidth, gm::kDigitCanvasHeight,
                                        gm::kDigitCanvasWidth};
    const gm::GrayImageView gray_view{gray.data(), gm::kDigitCanvasWidth, gm::kDigitCanvasHeight,
                                      gm::kDigitCanvasWidth};
    const gm::GlyphMatch zero = gm::classify_count_glyph(mask_view, gray_view, 0.75, 0.15);
    // 清晰 0 的孔洞与旧模板先验一致、旧/软模板分足够高，故 digit=0、score 高；
    // 但计数读数要求 digit>=1，0 即使分数高也不得被接受。
    CHECK(zero.digit == 0);
    CHECK_FALSE(zero.accepted);
    CHECK(zero.scores[0] == Catch::Approx(zero.score));
    CHECK(zero.score > 0.5);
    CHECK(zero.scores[10] == -std::numeric_limits<double>::infinity());

    // 空视图：无墨、无孔洞、无模板分，不猜且不接受；未参比类记 0、X 类为 -inf。
    const gm::BinaryImageView no_mask;
    const gm::GrayImageView no_gray;
    const gm::GlyphMatch none = gm::classify_count_glyph(no_mask, no_gray, 0.75, 0.15);
    CHECK(none.digit == -1);
    CHECK_FALSE(none.accepted);
    CHECK(none.score == 0.0);
    for (int digit = 0; digit < 10; ++digit) {
        CHECK(none.scores[static_cast<std::size_t>(digit)] == 0.0);
    }
    CHECK(none.scores[10] == -std::numeric_limits<double>::infinity());
}
