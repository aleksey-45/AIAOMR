#include "timesig_digits.hpp"

#include <cstddef>
#include <optional>
#include <utility>

namespace aiaomr::skeleton::detail {
namespace {

// BLSME 产品空间拍号数字库（P0 生成）：每数字 K=2 个 16x24 mean 原型；候选 0 = proposal。
#include "timesig_digit_template_data.inc"

static_assert(kTimesigDigitBegin.size() == kTimesigDigitKinds);
static_assert(kTimesigDigitCount.size() == kTimesigDigitKinds);
static_assert(kTimesigPrototypeHex.size() == kTimesigPrototypeCount);

// 编码常量（非阈值；用 const int 避免进入 C4 constexpr / px 候选）。
const int kHexDigitsPerPixel = 4;
const int kHexBitsPerPixel = 4;
const int kValueMax = 65535;

int hex_nibble(char value) {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return 0;
}

// uint16 软值（4 位 hex/像素，row-major 16x24）→ 与 normalize_mask 同量纲的 float canvas：
// value / 65535（0=纸，65535≈1=墨）。
GlyphCanvas decode_prototype(const char* hex_data) {
    GlyphCanvas canvas;
    for (std::size_t index = 0; index < canvas.values.size(); ++index) {
        int value = 0;
        for (int digit = 0; digit < kHexDigitsPerPixel; ++digit) {
            value = (value << kHexBitsPerPixel) |
                    hex_nibble(hex_data[index * kHexDigitsPerPixel + digit]);
        }
        canvas.values[index] = static_cast<float>(value) / static_cast<float>(kValueMax);
    }
    return canvas;
}

TimesigDigitBank build_timesig_digit_bank() {
    TimesigDigitBank bank;
    bank.begin = kTimesigDigitBegin;
    bank.count = kTimesigDigitCount;
    for (std::size_t index = 0; index < bank.candidates.size(); ++index) {
        bank.candidates[index] = decode_prototype(kTimesigPrototypeHex[index]);
        bank.norms[index] = glyph_squared_norm(bank.candidates[index]);
    }
    return bank;
}

} // namespace

const TimesigDigitBank& timesig_digit_bank() {
    static const TimesigDigitBank bank = build_timesig_digit_bank();
    return bank;
}

std::pair<std::optional<int>, double> match_timesig_canvas(const GlyphCanvas& canvas,
                                                           const SkeletonThresholds& thresholds) {
    const TimesigDigitBank& bank = timesig_digit_bank();
    const double canvas_norm = glyph_squared_norm(canvas);
    // proposal：只对 10 个数字的候选 0 打分；严格 > 保留先出现的小数字（同旧 tie 语义）。
    double proposal_best = 0.0;
    int proposal_digit = 0;
    for (int digit = 0; digit < kTimesigDigitKinds; ++digit) {
        const int index = bank.begin[digit] + kTimesigProposalCandidate;
        const double score =
            glyph_cosine(canvas, canvas_norm, bank.candidates[index], bank.norms[index]);
        if (score > proposal_best) {
            proposal_best = score;
            proposal_digit = digit;
        }
    }
    // verify：只看 proposal 最佳数字的 K 个候选；候选 0 的分已等于 proposal_best，复用以免
    // 重复一次余弦（画布/原型均非负，0 范数时两者都是 0）。
    const int begin = bank.begin[proposal_digit];
    double verify_best = proposal_best;
    for (int offset = 1; offset < bank.count[proposal_digit]; ++offset) {
        const int index = begin + offset;
        const double score =
            glyph_cosine(canvas, canvas_norm, bank.candidates[index], bank.norms[index]);
        if (score > verify_best) {
            verify_best = score;
        }
    }
    if (verify_best >= thresholds.marks.beat_type_digit_accept) {
        return {std::optional<int>(proposal_digit), verify_best};
    }
    return {std::nullopt, verify_best};
}

} // namespace aiaomr::skeleton::detail
