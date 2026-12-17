// P0-6：闷音 X 评分门控。X 只能单独成块且明显优于最佳数字时判 mute；普通数字不被 X
// 模板抢走。下方字形 mask 摘自 V 真实页既有证据框（非合成页/非评估样本），只作纯算法
// 单元测试输入；X 取自 da_shi_sui_xiong_kou cell 90，其余数字取自同一批真实裁片。
#include <cstddef>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

#include "../../tab/tab_digits.hpp"
#include "../../tab/tab_digits_internal.hpp"
#include "../../tab/tab_glyphs.hpp"

namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail;

namespace {

// 真实字形 mask 位图（'#'=墨，'.'=纸）。
const std::vector<std::string> kMuteX = {
    "#####...........####", ".####..........####.", ".#####........#####.", "..#####.......####..",
    "...####......####...", "....####....#####...", "....#####...####....", ".....####..####.....",
    "......########......", "......########......", ".......######.......", "........#####.......",
    ".......######.......", "......#######.......", "......########......", ".....####.#####.....",
    ".....####..#####....", "....####....####....", "...#####.....####...", "..#####......#####..",
    "..####........####..", ".####.........#####.", "#####..........#####", "####............####",
};

const std::vector<std::string> kDigit0 = {
    ".......###.......", "....#########....", "...###########...", "..#####...#####..",
    ".#####.....####..", ".####.......####.", ".###........####.", "####.........###.",
    "####.........###.", "####.........###.", "####.........####", "####.........####",
    "####.........####", "####.........####", "####.........####", "####.........####",
    "####.........###.", "####.........###.", ".###........####.", ".####.......####.",
    ".#####.....#####.", "..#####...#####..", "..############...", "....#########....",
    ".....#######.....",
};

const std::vector<std::string> kDigit4 = {
    "..........####...", ".........#####...", ".........#####...", "........######...",
    ".......#######...", ".......######....", "......###.###....", ".....###..####...",
    "....####..####...", "....###...####...", "...###....####...", "..####....####...",
    "..###.....####...", ".###......####...", "####......####...", "################.",
    "#################", "#################", ".........#####...", "..........####...",
    "..........####...", "..........####...", "..........####...", "..........###....",
};

const std::vector<std::string> kDigit5 = {
    "...############.", "...############.", "..#############.", "..####..........",
    "..###...........", "..###...........", "..###...........", "..##............",
    "..##########....", ".#############..", ".##############.", ".####.....#####.",
    ".###........####", "............####", ".............###", ".............###",
    ".............###", "###..........###", "####........####", "####........####",
    ".####......####.", ".##############.", "..############..", "....########....",
};

const std::vector<std::string> kDigit6 = {
    ".....########....", "....##########...", "...############..", "..#####....####..",
    "..####......####.", ".####.......####.", ".###.............", ".###.............",
    "####....##.......", "###...#######....", "###############..", "########..#####..",
    "######......####.", "#####.......####.", "####.........####", "####.........####",
    "####.........####", "####.........####", ".###.........####", ".####.......####.",
    "..####......####.", "..#####...#####..", "...###########...", "....#########....",
    "........#........",
};

const std::vector<std::string> kDigit9 = {
    "......######.......", "....##########.....", "...#############...", "..######...#####...",
    ".######.....#####..", ".#####.......#####.", ".####.........####.", "#####.........####.",
    "####..........#####", "####..........#####", "####..........#####", "#####.........#####",
    ".####.........#####", ".#####.......######", ".######.....#######", "..#################",
    "...################", "....#########.#####", ".......####...#####", "..............####.",
    "..............####.", "..##..........####.", ".####........####..", ".#####......#####..",
    "..#####....#####...", "..##############...", "...############....", "....#########......",
    ".......###.........",
};

// 6/8 防混淆回归掩码：均为 V/hanabi 真实裁片候选 mask（CLI dump 的 TAB crop 连通域，原样摘自
// `build/tmp/diag/rest-v/test_masks.txt`；非合成页、非评估样本，仅作纯算法单测输入）。
// - kDigit6LowMargin：m2×1.00 cell19（printed46）(2,6) 缺字形的候选，15×24；6:.939 8:.922
// - kDigit6Small：p2×0.70 cell65（printed103）(2,6) 缺字形候选，10×17；6:.950 8:.935
// - kDigit6NearMargin：m2×1.00 cell63 的已接受近 margin 真 6，15×24；margin≈0.022（原双闸已过）
// - kDigit8True/kDigit8TrueSmall：m2×1.00 / p2×0.70 cell5 的真 8，15×24 / 11×17
// - kDigit6Undecided：p2×1.00 cell63 的 6，6/8 覆盖率差 0.07（<0.10，无判别性证据）
const std::vector<std::string> kDigit6LowMargin = {
    ".......##......", "....########...", "...##########..", "..#####..#####.", ".####.....####.",
    ".####......####", ".###........##.", "####...........", "###............", "###..#######...",
    "#############..", "##############.", "#####.....####.", "#####......####", "####.......####",
    "###.........###", "###.........###", "###.........###", "####.......####", ".###.......####",
    ".####.....####.", "..#####.######.", "...##########..", "....#######....",
};

const std::vector<std::string> kDigit6Small = {
    "...####...", "..#######.", ".###...###", "###.....##", "##......##", "##........",
    "##.#####..", "#########.", "####...###", "###.....##", "##......##", "##......##",
    "##......##", "###.....##", ".###...###", "..#######.", "...####...",
};

const std::vector<std::string> kDigit6NearMargin = {
    ".......##......", "....########...", "...##########..", "..#####..#####.", ".####.....####.",
    ".###.......####", "####........##.", "###............", "###............", "###..######....",
    "#############..", "##############.", "#####.....####.", "####.......####", "####.......####",
    "###.........###", "###.........###", "###.........###", "####........###", ".###.......####",
    ".####.....####.", "..#####.######.", "...##########..", "....#######....",
};

const std::vector<std::string> kDigit8True = {
    ".....#####.....", "...#########...", "..###########..", ".#####...#####.", ".####.....####.",
    ".###.......###.", ".###.......####", ".###.......###.", ".####.....####.", "..####...####..",
    "...#########...", "...#########...", ".#############.", ".####.....####.", "####.......####",
    "###.........###", "###.........###", "###.........###", "###.........###", "####.......####",
    ".####.....####.", ".#############.", "..###########..", "....#######....",
};

const std::vector<std::string> kDigit8TrueSmall = {
    "...#####...", ".########..", ".###...###.", "###....###.", "###.....##.", ".##....###.",
    ".####.###..", "..#######..", ".####.####.", "###....###.", "##......###", "##......###",
    "##......###", "###.....##.", ".###..####.", "..#######..", "....##.....",
};

const std::vector<std::string> kDigit6Undecided = {
    "....########...", "...##########..", "..#####..#####.", ".####.....#####", ".###.......####",
    "####........##.", "####...........", "###............", "###..#######...", "#############..",
    "##############.", "#####.....####.", "####.......####", "####........###", "####........###",
    "###.........###", "###.........###", "####........###", ".###.......####", ".####.....####.",
    "..#####.######.", "...##########..", "....#######....",
};

detail::Candidate candidate_from_rows(const std::vector<std::string>& rows, int line = 0) {
    detail::Candidate candidate;
    candidate.height = static_cast<int>(rows.size());
    candidate.width = rows.empty() ? 0 : static_cast<int>(rows.front().size());
    candidate.line = line;
    candidate.mask.reserve(static_cast<std::size_t>(candidate.width) *
                           static_cast<std::size_t>(candidate.height));
    for (const std::string& row : rows) {
        for (const char cell : row) {
            candidate.mask.push_back(cell == '#' ? 1 : 0);
        }
    }
    return candidate;
}

std::vector<detail::TabBlock> classify_group(std::vector<detail::Candidate*>& items,
                                             int strings = 4) {
    std::vector<std::vector<detail::Candidate*>> groups = {items};
    measure::MeasureContext context;
    context.strings = strings;
    const measure::ReadOptions options;
    std::vector<detail::TabBlock> blocks;
    detail::build_tab_blocks(groups, context, options, blocks);
    return blocks;
}

std::vector<detail::TabBlock> classify_single(detail::Candidate& candidate) {
    std::vector<detail::Candidate*> items = {&candidate};
    return classify_group(items);
}

} // namespace

TEST_CASE("tab mute gate: X 必须明显优于最佳数字才判 mute", "[measure][tab][digits][mute]") {
    detail::GlyphMatch digit_match;
    digit_match.digit = 8;
    digit_match.score = 0.76;
    digit_match.margin = 0.10;
    digit_match.accepted = true;
    detail::GlyphMatch any_match;
    any_match.digit = detail::kMuteLabel;
    any_match.score = 0.98;
    any_match.margin = 0.22;
    any_match.accepted = true;

    // 单候选、非括号、X 领先 >= 阈值：判 mute。
    CHECK(detail::mute_gate_accepts(digit_match, any_match, true));
    // 多候选/括号内：即使 X accepted 也不判 mute。
    CHECK_FALSE(detail::mute_gate_accepts(digit_match, any_match, false));
    // X 领先不足且数字假设可接受：走数字，不判 mute。
    any_match.margin = detail::kMuteOverDigitMarginMin - 0.01;
    CHECK_FALSE(detail::mute_gate_accepts(digit_match, any_match, true));
    // 数字假设不可接受时，X accepted 即可判 mute（否则只能弃权）。
    digit_match.accepted = false;
    CHECK(detail::mute_gate_accepts(digit_match, any_match, true));
    // X 未 accepted 或最佳类别不是 X：不判 mute。
    any_match.margin = 0.22;
    any_match.accepted = false;
    CHECK_FALSE(detail::mute_gate_accepts(digit_match, any_match, true));
    any_match.accepted = true;
    any_match.digit = 8;
    CHECK_FALSE(detail::mute_gate_accepts(digit_match, any_match, true));
}

TEST_CASE("tab mute gate: 真实 X / 数字 mask 的两次分类与门控", "[measure][tab][digits][mute]") {
    const measure::ReadOptions options;
    const detail::GlyphClassifier classifier;
    const auto classify = [&](const std::vector<std::string>& rows, bool allow_mute) {
        const detail::Candidate candidate = candidate_from_rows(rows);
        return classifier.classify(candidate.mask, candidate.width, candidate.height,
                                   options.thresholds.glyphs.accept_min,
                                   options.thresholds.glyphs.margin_min, allow_mute);
    };

    // 真实 X：allow_mute=false 时不得出现类别 10；allow_mute=true 才可判 X。
    const detail::GlyphMatch x_without = classify(kMuteX, false);
    const detail::GlyphMatch x_with = classify(kMuteX, true);
    CHECK(x_without.digit != detail::kMuteLabel);
    CHECK(x_with.digit == detail::kMuteLabel);
    CHECK(x_with.accepted);
    CHECK(x_with.margin >= detail::kMuteOverDigitMarginMin);

    // 数字 0/4/5/6/9：两次分类都读出正确品数，且不被 X 抢成 mute。
    struct DigitCase {
        const std::vector<std::string>* rows;
        int expected;
    };
    const DigitCase cases[] = {
        {&kDigit0, 0}, {&kDigit4, 4}, {&kDigit5, 5}, {&kDigit6, 6}, {&kDigit9, 9}};
    for (const DigitCase& item : cases) {
        const detail::GlyphMatch digit_only = classify(*item.rows, false);
        const detail::GlyphMatch with_x = classify(*item.rows, true);
        CHECK(digit_only.accepted);
        CHECK(digit_only.digit == item.expected);
        CHECK(with_x.accepted);
        CHECK(with_x.digit == item.expected);
        CHECK(with_x.digit != detail::kMuteLabel);
    }
}

TEST_CASE("tab mute gate: 块装配时 X 判 mute、数字判品数、混组不猜",
          "[measure][tab][digits][mute]") {
    detail::Candidate x = candidate_from_rows(kMuteX);
    // 真实 V 的 X 在数字带内（x_like=false），门控不得依赖几何 x_like。
    x.x_like = false;
    const std::vector<detail::TabBlock> x_blocks = classify_single(x);
    REQUIRE(x_blocks.size() == 1);
    CHECK(x_blocks.front().readable);
    CHECK(x_blocks.front().mute);
    CHECK(x_blocks.front().value == 0);

    struct DigitCase {
        const std::vector<std::string>* rows;
        int expected;
    };
    const DigitCase cases[] = {
        {&kDigit0, 0}, {&kDigit4, 4}, {&kDigit5, 5}, {&kDigit6, 6}, {&kDigit9, 9}};
    for (const DigitCase& item : cases) {
        detail::Candidate digit = candidate_from_rows(*item.rows);
        const std::vector<detail::TabBlock> blocks = classify_single(digit);
        REQUIRE(blocks.size() == 1);
        CHECK(blocks.front().readable);
        CHECK_FALSE(blocks.front().mute);
        CHECK(blocks.front().value == item.expected);
    }

    // 5/6 同块两位数：逐个候选都走数字假设，不被 X 抢成 mute，整块读成 56。
    detail::Candidate digit5 = candidate_from_rows(kDigit5);
    detail::Candidate digit6 = candidate_from_rows(kDigit6);
    std::vector<detail::Candidate*> pair = {&digit5, &digit6};
    const std::vector<detail::TabBlock> pair_blocks = classify_group(pair);
    REQUIRE(pair_blocks.size() == 1);
    CHECK(pair_blocks.front().readable);
    CHECK_FALSE(pair_blocks.front().mute);
    CHECK(pair_blocks.front().value == 56);

    // X 与数字同组（若未来并块）：整块不猜，不判 mute、不当数字。
    detail::Candidate mixed_digit5 = candidate_from_rows(kDigit5);
    std::vector<detail::Candidate*> mixed = {&x, &mixed_digit5};
    const std::vector<detail::TabBlock> mixed_blocks = classify_group(mixed);
    REQUIRE(mixed_blocks.size() == 1);
    CHECK_FALSE(mixed_blocks.front().readable);
    CHECK_FALSE(mixed_blocks.front().mute);
    CHECK(mixed_blocks.front().reason == detail::kReasonGlyphUnreadable);
}

TEST_CASE("tab glyph 6/8: 覆盖率扩展接受低 margin 真 6、真 8 仍 8、无证据仍拒",
          "[measure][tab][digits][glyph]") {
    const measure::ReadOptions options;
    const detail::GlyphClassifier classifier;
    const auto classify = [&](const std::vector<std::string>& rows, double margin_min) {
        const detail::Candidate candidate = candidate_from_rows(rows);
        return classifier.classify(candidate.mask, candidate.width, candidate.height,
                                   options.thresholds.glyphs.accept_min, margin_min, false);
    };
    const double margin_min = options.thresholds.glyphs.margin_min;

    // 低 margin 真 6（m2×1.00 cell19 / p2×0.70 cell65）：6 与 8 分差 0.018/0.016 < 0.02，
    // 旧双闸拒收；6/8 判别性像素覆盖率明显偏向 6，扩展分支接受且仍读 6。
    const std::vector<std::string>* const low6_rows[] = {&kDigit6LowMargin, &kDigit6Small};
    for (const std::vector<std::string>* rows : low6_rows) {
        const detail::GlyphMatch match = classify(*rows, margin_min);
        CHECK(match.accepted);
        CHECK(match.digit == 6);
        CHECK(match.margin >= margin_min);
    }
    // 原本已通过双闸的近 margin 真 6（m2×1.00 cell63，margin 0.022）与真 8（m2×1.00 / p2×0.70
    // cell5）保持原结果：6 仍 6、8 仍 8，不被 6/8 分支翻成 6。
    const detail::GlyphMatch near_margin_6 = classify(kDigit6NearMargin, margin_min);
    CHECK(near_margin_6.accepted);
    CHECK(near_margin_6.digit == 6);
    const std::vector<std::string>* const true8_rows[] = {&kDigit8True, &kDigit8TrueSmall};
    for (const std::vector<std::string>* rows : true8_rows) {
        const detail::GlyphMatch match = classify(*rows, margin_min);
        CHECK(match.accepted);
        CHECK(match.digit == 8);
    }

    // 无判别性证据仍拒：p2×1.00 cell63 的真 6，6/8 覆盖率差仅 0.07 < 0.10；把 margin 闸放到
    // 0.05（使 6/8 近同分分支生效的边界）后，覆盖率不可判 → 保持拒收，不回退 top_bar、不猜。
    const detail::GlyphMatch undecided = classify(kDigit6Undecided, 0.05);
    CHECK_FALSE(undecided.accepted);
    CHECK(undecided.digit == 6);

    // 覆盖率决策单测（数值取自上面真实 mask 的离线复算）：真 6 → 6，真 8 → 8；
    // 覆盖率差 < 0.10 或任一签名有效像素不足（-1）→ 不猜。
    CHECK(detail::glyph_pair_68_choice(0.500, 0.161) == 6);
    CHECK(detail::glyph_pair_68_choice(0.333, 0.226) == 6);
    CHECK(detail::glyph_pair_68_choice(0.250, 0.419) == 8);
    CHECK(detail::glyph_pair_68_choice(0.300, 0.390) == -1);
    CHECK(detail::glyph_pair_68_choice(-1.0, 0.419) == -1);
    CHECK(detail::glyph_pair_68_choice(0.250, -1.0) == -1);

    // 端到端块装配：低 margin 真 6 的块恢复可读（旧路径会记 glyph_unreadable → TAB FN）。
    detail::Candidate low6 = candidate_from_rows(kDigit6LowMargin);
    const std::vector<detail::TabBlock> low6_blocks = classify_single(low6);
    REQUIRE(low6_blocks.size() == 1);
    CHECK(low6_blocks.front().readable);
    CHECK(low6_blocks.front().value == 6);
    CHECK(low6_blocks.front().reason.empty());
    detail::Candidate true8 = candidate_from_rows(kDigit8True);
    const std::vector<detail::TabBlock> true8_blocks = classify_single(true8);
    REQUIRE(true8_blocks.size() == 1);
    CHECK(true8_blocks.front().readable);
    CHECK(true8_blocks.front().value == 8);
}
