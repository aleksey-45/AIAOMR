// T02：共用 glyph 匹配内核单测（binary F1 / soft 加权 ZNCC / clef-acc 银行 / measure 兼容层）。
// 只用合成小画布与 T01 原型；无真实裁片、无阈值改动。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/glyph_match/clef_acc_match.hpp"
#include "aiaomr/common/glyph_match/glyph_match.hpp"
#include "../../internal/template_match.hpp"
#include "../../staff/wzncc.hpp"

namespace gm = aiaomr::common::glyph_match;
namespace gt = aiaomr::common::glyph_templates;
namespace mt = aiaomr::measure::detail::templ;
namespace mw = aiaomr::measure::detail::wzncc;

namespace {

gm::BinaryTemplate solid_3x3() {
    return gm::BinaryTemplate{3, 3, std::vector<std::uint8_t>(9, 1)};
}

gm::BinaryTemplate single_center_5x5() {
    gm::BinaryTemplate tmpl{5, 5, std::vector<std::uint8_t>(25, 0)};
    tmpl.pixels[2 * 5 + 2] = 1;
    return tmpl;
}

void set_block(std::vector<std::uint8_t>& image, int width, int x, int y, int w, int h) {
    for (int dy = 0; dy < h; ++dy) {
        for (int dx = 0; dx < w; ++dx) {
            image[static_cast<std::size_t>(y + dy) * static_cast<std::size_t>(width) +
                  static_cast<std::size_t>(x + dx)] = 1;
        }
    }
}

std::vector<std::uint8_t> embed_binary(const gm::BinaryTemplate& patch, int pad, int& width,
                                       int& height) {
    width = patch.width + 2 * pad;
    height = patch.height + 2 * pad;
    std::vector<std::uint8_t> canvas(
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    for (int y = 0; y < patch.height; ++y) {
        for (int x = 0; x < patch.width; ++x) {
            canvas[static_cast<std::size_t>(y + pad) * static_cast<std::size_t>(width) +
                   static_cast<std::size_t>(x + pad)] = patch.at(x, y);
        }
    }
    return canvas;
}

std::vector<float> embed_soft(const gm::SoftTemplate& patch, int pad, int& width, int& height) {
    width = patch.width + 2 * pad;
    height = patch.height + 2 * pad;
    std::vector<float> canvas(static_cast<std::size_t>(width) * static_cast<std::size_t>(height),
                              0.0f);
    for (int y = 0; y < patch.height; ++y) {
        for (int x = 0; x < patch.width; ++x) {
            canvas[static_cast<std::size_t>(y + pad) * static_cast<std::size_t>(width) +
                   static_cast<std::size_t>(x + pad)] = patch.at(x, y);
        }
    }
    return canvas;
}

} // namespace

TEST_CASE("glyph_match: binary F1 tolerance, coverage/precision and nearest resample",
          "[measure][glyph_match]") {
    const gm::BinaryTemplate center = single_center_5x5();
    std::vector<std::uint8_t> target(9 * 9, 0);
    set_block(target, 9, 4, 4, 1, 1);
    gm::TemplateScore score = gm::score_binary_at(gm::binary_view(target, 9, 9), center, 2, 2);
    CHECK(score.score == Catch::Approx(1.0));
    CHECK(score.w == 5);

    // 额外墨迹在 bbox 角上、离模板墨 Chebyshev 2px → 不被 1px 容差解释，precision 降为 .5。
    set_block(target, 9, 2, 2, 1, 1);
    score = gm::score_binary_at(gm::binary_view(target, 9, 9), center, 2, 2);
    CHECK(score.coverage == Catch::Approx(1.0));
    CHECK(score.precision == Catch::Approx(0.5));
    CHECK(score.score == Catch::Approx(2.0 / 3.0));
    CHECK(gm::passes(score, gm::ShapeGate{0.5, 0.4, 0.6}));
    CHECK_FALSE(gm::passes(score, gm::ShapeGate{0.5, 0.6, 0.6}));

    // 模板两处墨、目标只有一处 → coverage .5、precision 1、F1 2/3。
    gm::BinaryTemplate sparse{5, 5, std::vector<std::uint8_t>(25, 0)};
    sparse.pixels[0] = 1;
    sparse.pixels[24] = 1;
    std::vector<std::uint8_t> one(9 * 9, 0);
    set_block(one, 9, 2, 2, 1, 1);
    score = gm::score_binary_at(gm::binary_view(one, 9, 9), sparse, 2, 2);
    CHECK(score.coverage == Catch::Approx(0.5));
    CHECK(score.precision == Catch::Approx(1.0));
    CHECK(score.score == Catch::Approx(2.0 / 3.0));
    CHECK(gm::passes(score, gm::ShapeGate{0.5, 0.9, 0.6}));
    CHECK_FALSE(gm::passes(score, gm::ShapeGate{0.6, 0.9, 0.6}));

    // 越界/空模板 → 全零 TemplateScore。
    CHECK(gm::score_binary_at(gm::binary_view(one, 9, 9), sparse, -1, 0).w == 0);
    CHECK(gm::score_binary_at(gm::binary_view(one, 9, 9), sparse, 5, 2).score == 0.0);
    CHECK(gm::score_binary_at(gm::binary_view(one, 9, 9), gm::BinaryTemplate{}, 0, 0).score == 0.0);

    // 最近邻重采样：2x2 → 4x4 精确复制；ASCII rows 与 BinaryTemplate 同结果。
    gm::BinaryTemplate two{2, 2, {1, 0, 0, 1}};
    const gm::BinaryTemplate four = gm::resample_binary_template(two, 4, 4);
    REQUIRE(four.pixels.size() == 16);
    const std::array<std::uint8_t, 16> expected = {1, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1, 0, 0, 1, 1};
    CHECK(four.pixels == std::vector<std::uint8_t>(expected.begin(), expected.end()));
    const char* rows[2] = {"#.", ".#"};
    const gm::BinaryTemplate from_rows = gm::resample_binary_rows(rows, 2, 2, 4, 4);
    CHECK(from_rows.pixels == four.pixels);
    CHECK(gm::resample_binary_template(two, 2, 2).pixels == two.pixels);

    // 带 stride 的原始画布与紧致画布评分相同。
    std::vector<std::uint8_t> strided(9 * 12, 0);
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x < 9; ++x) {
            strided[static_cast<std::size_t>(y) * 12 + static_cast<std::size_t>(x)] =
                target[static_cast<std::size_t>(y) * 9 + static_cast<std::size_t>(x)];
        }
    }
    const gm::BinaryImageView strided_view{strided.data(), 9, 9, 12};
    const double contiguous_score =
        gm::score_binary_at(gm::binary_view(target, 9, 9), center, 2, 2).score;
    CHECK(gm::score_binary_at(strided_view, center, 2, 2).score == Catch::Approx(contiguous_score));
}

TEST_CASE("glyph_match: scan_line anchor, NMS and measure cv::Mat compatibility shim",
          "[measure][glyph_match]") {
    const gm::BinaryTemplate solid = solid_3x3();
    const gm::ShapeGate gate{0.99, 0.99, 0.99};
    std::vector<std::uint8_t> target(20 * 10, 0);
    set_block(target, 20, 5, 2, 3, 3);
    set_block(target, 20, 12, 2, 3, 3);
    std::vector<gm::TemplateScore> hits =
        gm::scan_line_binary(gm::binary_view(target, 20, 10), solid, 4, false, gate);
    REQUIRE(hits.size() == 2);
    std::sort(hits.begin(), hits.end(),
              [](const gm::TemplateScore& left, const gm::TemplateScore& right) {
                  return left.x < right.x;
              });
    // 1px 容差下 solid 3x3 在 x=4..6 都得 1 分；NMS 只留一个，不固定其精确 x。
    CHECK(hits[0].x >= 4);
    CHECK(hits[0].x <= 6);
    CHECK(hits[0].y == 2);
    CHECK(hits[1].x >= 11);
    CHECK(hits[1].x <= 13);
    CHECK(hits[0].score == Catch::Approx(1.0));

    // 模板底边锚定：anchor_y=4、h=3 → y=2；y±2 内（块在 y=4）仍应命中并返回整图 y。
    std::vector<std::uint8_t> lower(20 * 12, 0);
    set_block(lower, 20, 5, 4, 3, 3);
    hits = gm::scan_line_binary(gm::binary_view(lower, 20, 12), solid, 4, false, gate);
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].x >= 4);
    CHECK(hits[0].x <= 6);
    CHECK(hits[0].y == 4);
    // center_anchor=true：anchor_y=5 → y=5-h/2=4，块在 y=4 命中。
    hits = gm::scan_line_binary(gm::binary_view(lower, 20, 12), solid, 5, true, gate);
    REQUIRE(hits.size() == 1);
    CHECK(hits[0].y == 4);
    // NMS：x=5 与 x=6 两块形成 3x4 实心块（命中 x=4..7，中心 5.5..8.5）；NMS 只留一个。
    std::vector<std::uint8_t> clustered(20 * 10, 0);
    set_block(clustered, 20, 5, 2, 3, 3);
    set_block(clustered, 20, 6, 2, 3, 3);
    hits = gm::scan_line_binary(gm::binary_view(clustered, 20, 10), solid, 4, false, gate);
    CHECK(hits.size() == 1);

    // measure 兼容层：cv::Mat（含非连续 colRange 视图）+ 旧 nested rows，结果与 common 一致。
    cv::Mat big(10, 26, CV_8U, cv::Scalar(0));
    cv::Mat target_mat = big.colRange(3, 23);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            target_mat.at<std::uint8_t>(2 + y, 5 + x) = 1;
        }
    }
    const std::vector<std::vector<std::uint8_t>> nested(3, std::vector<std::uint8_t>(3, 1));
    const auto shim_hits = mt::scan_line(target_mat, nested, 4, false, gate);
    REQUIRE(shim_hits.size() == 1);
    CHECK(shim_hits[0].x >= 4);
    CHECK(shim_hits[0].x <= 6);
    CHECK(shim_hits[0].y == 2);
}

TEST_CASE("glyph_match: weighted ZNCC math, mask and wzncc compatibility shim",
          "[measure][glyph_match]") {
    const std::vector<float> ink = {0.0f, 1.0f, 0.0f, 1.0f};
    const std::vector<float> same = {0.0f, 1.0f, 0.0f, 1.0f};
    const std::vector<float> inverse = {1.0f, 0.0f, 1.0f, 0.0f};
    const std::vector<float> ones = {1.0f, 1.0f, 1.0f, 1.0f};
    const gm::FloatImageView ink_view = gm::float_view(ink, 2, 2);
    CHECK(gm::weighted_zncc(ink_view, gm::float_view(same, 2, 2)) == Catch::Approx(1.0));
    CHECK(gm::weighted_zncc(ink_view, gm::float_view(inverse, 2, 2)) == Catch::Approx(-1.0));
    CHECK(gm::weighted_zncc(ink_view, gm::float_view(same, 2, 2), gm::float_view(ones, 2, 2)) ==
          Catch::Approx(1.0));
    // 权重只落在一个像素 → 常量化 → 0。
    CHECK(gm::weighted_zncc(ink_view, gm::float_view(same, 2, 2),
                            gm::float_view(std::vector<float>{1.0f, 0.0f, 0.0f, 0.0f}, 2, 2)) ==
          0.0);
    // 尺寸不一致 → 0。
    CHECK(gm::weighted_zncc(ink_view, gm::float_view(std::vector<float>{0.0f, 1.0f}, 2, 1)) == 0.0);

    // mask 非 0 处权重乘 factor：index 1 的差异被 mask 掉后 NCC 从 1/sqrt(3) 变为 1。
    const std::vector<float> templ = {0.0f, 0.0f, 0.0f, 1.0f};
    CHECK(gm::weighted_zncc(ink_view, gm::float_view(templ, 2, 2), gm::float_view(ones, 2, 2)) ==
          Catch::Approx(1.0 / std::sqrt(3.0)));
    const std::vector<std::uint8_t> mask_pixels = {0, 1, 0, 0};
    const gm::BinaryImageView mask{mask_pixels.data(), 2, 2, 2};
    CHECK(gm::weighted_zncc(ink_view, gm::float_view(templ, 2, 2), gm::float_view(ones, 2, 2),
                            &mask, 0.0) == Catch::Approx(1.0));
    CHECK(gm::weighted_zncc(ink_view, gm::float_view(templ, 2, 2), gm::float_view(ones, 2, 2),
                            &mask, 1.0) == Catch::Approx(1.0 / std::sqrt(3.0)));

    // measure 兼容层：cv::Mat CV_32F + CV_8U mask 与 common 同值；旧空 weight 仍返回 0。
    float ink_data[4] = {0.0f, 1.0f, 0.0f, 1.0f};
    float templ_data[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    const cv::Mat ink_mat(2, 2, CV_32F, ink_data);
    const cv::Mat templ_mat(2, 2, CV_32F, templ_data);
    const cv::Mat weight_mat = cv::Mat::ones(2, 2, CV_32F);
    cv::Mat mask_mat(2, 2, CV_8U, cv::Scalar(0));
    mask_mat.at<std::uint8_t>(0, 1) = 1;
    CHECK(mw::weighted_zncc(ink_mat, templ_mat, weight_mat) == Catch::Approx(1.0 / std::sqrt(3.0)));
    CHECK(mw::weighted_zncc(ink_mat, templ_mat, weight_mat, &mask_mat, 0.0) == Catch::Approx(1.0));
    CHECK(mw::weighted_zncc(ink_mat, templ_mat, cv::Mat()) == 0.0);
}

TEST_CASE("glyph_match: soft template resampling/NCC and clef soft bank",
          "[measure][glyph_match]") {
    const gm::SoftTemplate tmpl{3, 3, {0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f, 0.7f, 0.8f, 0.9f}};
    const gm::SoftTemplate upscaled = gm::resample_soft_template(tmpl, 6, 6);
    REQUIRE(upscaled.width == 6);
    REQUIRE(upscaled.alpha.size() == 36);
    CHECK(gm::soft_zncc_at(gm::float_view(upscaled.alpha, 6, 6), tmpl) == Catch::Approx(1.0));
    CHECK(gm::soft_zncc_at(gm::float_view(upscaled.alpha, 6, 6), tmpl,
                           gm::float_view(std::vector<float>(36, 1.0f), 6, 6)) ==
          Catch::Approx(1.0));
    CHECK(gm::resample_soft_template(tmpl, 3, 3).alpha == tmpl.alpha);

    const std::span<const gm::SoftTemplate> bank = gm::clef_acc_soft_prototypes();
    REQUIRE(bank.size() == 9);
    for (int index = 0; index < 4; ++index) {
        const gm::SoftTemplate scaled = gm::resample_soft_template(
            bank[static_cast<std::size_t>(index)], 2 * bank[static_cast<std::size_t>(index)].width,
            2 * bank[static_cast<std::size_t>(index)].height);
        int width = 0;
        int height = 0;
        const std::vector<float> canvas = embed_soft(scaled, 4, width, height);
        const gm::ClefAccBankMatch match =
            gm::match_soft_bank_at(gm::float_view(canvas, width, height), gm::kClefCandidateKinds,
                                   4, 4, scaled.width, scaled.height);
        CHECK(match.kind == gt::clef_acc_prototypes()[static_cast<std::size_t>(index)].kind);
        CHECK(match.prototype == index);
        CHECK(match.score == Catch::Approx(1.0));
        CHECK(match.margin > 0.0);
        CHECK(match.second_score < match.score);
    }
}

TEST_CASE("glyph_match: clef/acc binary bank native, verify and scaled candidates",
          "[measure][glyph_match]") {
    const std::span<const gm::BinaryTemplate> bank = gm::clef_acc_binary_prototypes();
    const auto& records = gt::clef_acc_prototypes();
    REQUIRE(bank.size() == 9);
    REQUIRE(records.size() == bank.size());
    for (int index = 0; index < 9; ++index) {
        const gm::BinaryTemplate& base = bank[static_cast<std::size_t>(index)];
        int width = 0;
        int height = 0;
        const std::vector<std::uint8_t> canvas = embed_binary(base, 3, width, height);
        const std::span<const gm::ClefAccKind> candidates =
            records[static_cast<std::size_t>(index)].kind <= 1
                ? std::span<const gm::ClefAccKind>(gm::kClefCandidateKinds)
                : std::span<const gm::ClefAccKind>(gm::kAccidentalCandidateKinds);
        const gm::ClefAccBankMatch match = gm::match_binary_bank_at(
            gm::binary_view(canvas, width, height), candidates, 3, 3, base.width, base.height);
        REQUIRE(match.kind == records[static_cast<std::size_t>(index)].kind);
        CHECK(match.prototype == index);
        CHECK(match.score == Catch::Approx(1.0));
        CHECK(match.margin > 0.0);
        CHECK(match.kind_prototypes[static_cast<std::size_t>(match.kind)] == index);
    }

    // 缩小候选：sharp_0 重采样到 0.7×（29x78）；全 bank 重采样到同尺寸，1px 容差 F1 = 1。
    const gm::BinaryTemplate& sharp_base = bank[4];
    const int scaled_w = 29;
    const int scaled_h = 78;
    const gm::BinaryTemplate sharp_scaled =
        gm::resample_binary_template(sharp_base, scaled_w, scaled_h);
    int width = 0;
    int height = 0;
    const std::vector<std::uint8_t> canvas = embed_binary(sharp_scaled, 2, width, height);
    const gm::ClefAccBankMatch scaled_match =
        gm::match_binary_bank_at(gm::binary_view(canvas, width, height),
                                 gm::kAccidentalCandidateKinds, 2, 2, scaled_w, scaled_h);
    CHECK(scaled_match.kind == static_cast<int>(gm::ClefAccKind::kSharp));
    CHECK(scaled_match.prototype == 4);
    CHECK(scaled_match.score == Catch::Approx(1.0));

    // 单个候选 kind：margin = score、second_score = 0；非法框/空候选 → kind=-1。
    const gm::BinaryTemplate& flat_base = bank[5];
    const std::vector<std::uint8_t> flat_canvas = embed_binary(flat_base, 1, width, height);
    const std::array<gm::ClefAccKind, 1> only_flat = {gm::ClefAccKind::kFlat};
    const gm::ClefAccBankMatch single =
        gm::match_binary_bank_at(gm::binary_view(flat_canvas, width, height), only_flat, 1, 1,
                                 flat_base.width, flat_base.height);
    CHECK(single.kind == static_cast<int>(gm::ClefAccKind::kFlat));
    CHECK(single.second_score == 0.0);
    CHECK(single.margin == single.score);
    CHECK(gm::match_binary_bank_at(gm::binary_view(flat_canvas, width, height),
                                   gm::kAccidentalCandidateKinds, -1, 0, 3, 3)
              .kind == -1);
    CHECK(gm::match_binary_bank_at(gm::binary_view(flat_canvas, width, height),
                                   std::span<const gm::ClefAccKind>(), 0, 0, 3, 3)
              .kind == -1);
}

TEST_CASE("glyph_match: clef/acc deg 锁定原型按等比配方缩放、缓存稳定、非法 deg 为空",
          "[measure][glyph_match][deg]") {
    const auto& records = gt::clef_acc_prototypes();
    const auto base = gm::clef_acc_binary_prototypes();
    REQUIRE(base.size() == static_cast<std::size_t>(gt::kClefAccPrototypeCount));
    const auto expected_size = [&](std::size_t index, double deg, int src_w, int src_h) {
        const double scale =
            deg * 0.5 * (records[index].width_deg / src_w + records[index].height_deg / src_h);
        return std::pair{std::max(1, static_cast<int>(std::lround(src_w * scale))),
                         std::max(1, static_cast<int>(std::lround(src_h * scale)))};
    };
    for (const double deg : {8.0, 16.0, 20.0, 33.3}) {
        const auto bank = gm::clef_acc_binary_prototypes_for_deg(deg);
        REQUIRE(bank.size() == base.size());
        for (std::size_t index = 0; index < bank.size(); ++index) {
            const auto [width, height] =
                expected_size(index, deg, base[index].width, base[index].height);
            CHECK(bank[index].width == width);
            CHECK(bank[index].height == height);
            // 等比：宽高比与源一致（只差取整误差）。
            CHECK(std::abs(static_cast<double>(bank[index].width) * base[index].height -
                           static_cast<double>(bank[index].height) * base[index].width) <=
                  static_cast<double>(std::max(base[index].width, base[index].height)));
        }
        // 重复调用命中同一缓存：指针与尺寸稳定。
        const auto again = gm::clef_acc_binary_prototypes_for_deg(deg);
        REQUIRE(again.size() == bank.size());
        CHECK(again.data() == bank.data());
    }
    // soft 侧同一配方。
    const auto soft_base = gm::clef_acc_soft_prototypes();
    const auto soft = gm::clef_acc_soft_prototypes_for_deg(16.0);
    REQUIRE(soft.size() == soft_base.size());
    for (std::size_t index = 0; index < soft.size(); ++index) {
        const auto [width, height] =
            expected_size(index, 16.0, soft_base[index].width, soft_base[index].height);
        CHECK(soft[index].width == width);
        CHECK(soft[index].height == height);
    }
    // 非法 deg：空 span（不缓存、不崩）。
    CHECK(gm::clef_acc_binary_prototypes_for_deg(0.0).empty());
    CHECK(gm::clef_acc_binary_prototypes_for_deg(-5.0).empty());
    CHECK(gm::clef_acc_binary_prototypes_for_deg(std::numeric_limits<double>::quiet_NaN()).empty());
    CHECK(gm::clef_acc_soft_prototypes_for_deg(0.0).empty());
}
