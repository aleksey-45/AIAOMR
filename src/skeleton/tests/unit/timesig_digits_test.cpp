// TimesigDigitBank 回归：K=2 / 候选 0 = proposal；proposal → verify 路径、verifier-only 与拒绝。
#include "catch_amalgamated.hpp"

#include <cmath>
#include <cstddef>

#include "aiaomr/skeleton/api.hpp"
#include "../../system/common.hpp"
#include "../../system/timesig_digits.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;

namespace {

double cosine(const detail::GlyphCanvas& a, const detail::GlyphCanvas& b) {
    double dot = 0.0;
    double norm_a = 0.0;
    double norm_b = 0.0;
    for (std::size_t index = 0; index < a.values.size(); ++index) {
        dot += static_cast<double>(a.values[index]) * b.values[index];
        norm_a += static_cast<double>(a.values[index]) * a.values[index];
        norm_b += static_cast<double>(b.values[index]) * b.values[index];
    }
    return dot / (std::sqrt(norm_a) * std::sqrt(norm_b));
}

} // namespace

TEST_CASE("timesig digit bank: K=2 per digit, candidate 0 is proposal",
          "[skeleton][timesig-digits]") {
    using namespace detail;
    const TimesigDigitBank& bank = timesig_digit_bank();
    CHECK(kTimesigDigitKinds == 10);
    CHECK(kTimesigPrototypeCount == 20);
    CHECK(kTimesigProposalCandidate == 0);
    int total = 0;
    for (int digit = 0; digit < kTimesigDigitKinds; ++digit) {
        INFO("digit=" << digit);
        CHECK(bank.begin[digit] == total);
        CHECK(bank.count[digit] == 2);
        CHECK(bank.norms[bank.begin[digit]] > 0.0);
        CHECK(bank.norms[bank.begin[digit] + 1] > 0.0);
        // proposal 与 verifier-only 是两张不同的 mean 原型。
        CHECK(cosine(bank.candidates[bank.begin[digit]], bank.candidates[bank.begin[digit] + 1]) <
              0.999);
        total += bank.count[digit];
    }
    CHECK(total == kTimesigPrototypeCount);
}

TEST_CASE("match_timesig_canvas: proposal path, verifier-only path and reject",
          "[skeleton][timesig-digits]") {
    using namespace detail;
    const TimesigDigitBank& bank = timesig_digit_bank();
    const skeleton::SkeletonThresholds thresholds;
    CHECK(thresholds.marks.beat_type_digit_accept == 0.87);

    // proposal 路径：候选 0 自身 → 该数字，verify 分 ≈ 1。
    const int proposal_six = bank.begin[6] + kTimesigProposalCandidate;
    const auto proposal = match_timesig_canvas(bank.candidates[proposal_six], thresholds);
    REQUIRE(proposal.first.has_value());
    CHECK(*proposal.first == 6);
    CHECK(proposal.second > 0.9999);

    // verifier-only 路径：数字 4 的候选 1 不在 proposal 集里；verify 必须把它的分算进来
    // （只看候选 0 得 ≈0.926，取 K 个候选 max 得 ≈1.0）。
    const int verifier_four = bank.begin[4] + 1;
    const double proposal_only =
        cosine(bank.candidates[verifier_four], bank.candidates[bank.begin[4]]);
    const auto verified = match_timesig_canvas(bank.candidates[verifier_four], thresholds);
    REQUIRE(verified.first.has_value());
    CHECK(*verified.first == 4);
    CHECK(verified.second > 0.9999);
    CHECK(verified.second > proposal_only + 0.05);

    // 拒绝：全 1 画布最高 verify ≈0.852 < 0.87 → 无数字。
    GlyphCanvas flat;
    flat.values.fill(1.0f);
    const auto rejected = match_timesig_canvas(flat, thresholds);
    CHECK_FALSE(rejected.first.has_value());
    CHECK(rejected.second < thresholds.marks.beat_type_digit_accept);

    // 拒绝：空画布零范数 → {nullopt, 0}，不产生 NaN。
    const GlyphCanvas empty;
    const auto zero = match_timesig_canvas(empty, thresholds);
    CHECK_FALSE(zero.first.has_value());
    CHECK(zero.second == 0.0);
}
