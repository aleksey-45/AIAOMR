// 梁厚回归：谱线采样污染下的厚梁厚度自适应、单样本厚梁不被 ratio 上限拒、灰度谷双梁分层。
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "catch_amalgamated.hpp"

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../staff/beam/beam_scan.hpp"
#include "../../staff/beam/internal.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail::staff;

namespace {

// 厚梁字体的合成格：8 根 2px 符干 + 4 条 11px 平梁（yuai deg21 实测尺寸）；
// 谱线横穿符干自由端高度，让非梁相邻 stem 对的采样落到谱线（2px）。
struct ThickCanvas {
    static constexpr int kWidth = 700;
    static constexpr int kHeight = 200;
    std::vector<uint8_t> ink = std::vector<uint8_t>(static_cast<std::size_t>(kWidth) * kHeight, 0);

    void set(int x, int y) {
        if (x >= 0 && x < kWidth && y >= 0 && y < kHeight) {
            ink[static_cast<std::size_t>(y) * kWidth + static_cast<std::size_t>(x)] = 1;
        }
    }
};

measure::Stem thick_stem(int x, int top) {
    measure::Stem stem;
    stem.x = static_cast<float>(x);
    stem.up = true;
    stem.y_top = static_cast<float>(top);
    stem.y_bottom = static_cast<float>(top + 70);
    stem.box = common::Rect{x - 1, top, 2, 70};
    return stem;
}

} // namespace

// 梁厚实测样本会被非梁 stem 对的谱线采样污染（yuai cell32 样本 2,2,2,2,13,2,13，
// 中位数=2 把厚梁估成 0.095deg，梁厚/符干宽比上限把 4 条真实梁拒掉 2 条）。
// 回归：上四分位估计后 4 条都应检出，且所有符干被认领为 1 层。
TEST_CASE("beam: 谱线采样污染下厚梁厚度自适应取上四分位", "[measure][staff][beam]") {
    ThickCanvas canvas;
    const std::vector<int> stem_xs{61, 138, 214, 290, 366, 444, 520, 596};
    constexpr int kTop = 53;
    constexpr int kStemWidth = 2;
    constexpr int kBeamThickness = 11;
    // 谱线：横穿自由端高度（两行 2px 谱线），非梁对采样到 2px。
    for (int x = 0; x < ThickCanvas::kWidth; ++x) {
        canvas.set(x, kTop);
        canvas.set(x, kTop + 1);
    }
    for (const int x : stem_xs) {
        for (int y = kTop; y <= kTop + 70; ++y) {
            for (int dx = 0; dx < kStemWidth; ++dx) {
                canvas.set(x - kStemWidth / 2 + dx, y);
            }
        }
    }
    for (std::size_t pair = 0; pair < stem_xs.size(); pair += 2) {
        for (int x = stem_xs[pair]; x <= stem_xs[pair + 1]; ++x) {
            for (int y = kTop; y < kTop + kBeamThickness; ++y) {
                canvas.set(x, y);
            }
        }
    }
    cv::Mat binary(ThickCanvas::kHeight, ThickCanvas::kWidth, CV_8U, canvas.ink.data());
    std::vector<measure::Stem> stems;
    for (const int x : stem_xs) {
        stems.push_back(thick_stem(x, kTop));
    }
    std::vector<measure::BeamMark> beams;
    detail::detect_beams(binary, 21.0, std::vector<float>{}, stems,
                         measure::StaffSymbolOptions::Beams{}, beams);
    REQUIRE(beams.size() == 4);
    for (const measure::BeamMark& beam : beams) {
        CHECK(beam.stems.size() == 2);
        CHECK(beam.layer == 1);
    }
    for (const measure::Stem& stem : stems) {
        CHECK(stem.beam_layers == 1);
    }
}

// 单样本（全格只有一条梁）不触发厚度自适应时，厚梁也不能被 ratio 上限拒掉：
// 上限由 deg 归一化的绝对梁厚（thickness_max_px）负责，ratio 只卡“梁比符干还薄”。
TEST_CASE("beam: 无自适应样本时厚梁不被 ratio 上限拒", "[measure][staff][beam]") {
    ThickCanvas canvas;
    const std::vector<int> stem_xs{64, 158, 224, 290, 383};
    constexpr int kTop = 45;
    constexpr int kBeamThickness = 13;
    for (const int x : stem_xs) {
        for (int y = kTop; y <= kTop + 70; ++y) {
            for (int dx = 0; dx < 2; ++dx) {
                canvas.set(x - 1 + dx, y);
            }
        }
    }
    // 只有中间一对成梁（其余 stem 对之间没有墨，采样不足 2 个 → 不触发自适应）。
    for (int x = stem_xs[1]; x <= stem_xs[2]; ++x) {
        for (int y = kTop; y < kTop + kBeamThickness; ++y) {
            canvas.set(x, y);
        }
    }
    cv::Mat binary(ThickCanvas::kHeight, ThickCanvas::kWidth, CV_8U, canvas.ink.data());
    std::vector<measure::Stem> stems;
    for (const int x : stem_xs) {
        stems.push_back(thick_stem(x, kTop));
    }
    std::vector<measure::BeamMark> beams;
    detail::detect_beams(binary, 20.0, std::vector<float>{}, stems,
                         measure::StaffSymbolOptions::Beams{}, beams);
    REQUIRE(beams.size() == 1);
    CHECK(beams.front().stems == std::vector<int>{1, 2});
}
// 粘连双梁：二值上是一条 11px 实心带（两条 5px 梁线 + 1px 间隙被抗锯齿填平），
// 灰度剖面上间隙仍是浅谷。只数带数会读成八分；灰度峰数应读出 2 层。
// 厚单梁（同厚度、无谷）保持 1 层，见上一个 CASE。
TEST_CASE("beam: 灰度谷把粘连双梁读成 2 层", "[measure][staff][beam]") {
    ThickCanvas canvas;
    cv::Mat ink_float(ThickCanvas::kHeight, ThickCanvas::kWidth, CV_32F, cv::Scalar(0.0f));
    const std::vector<int> stem_xs{61, 138, 214, 290, 366, 444, 520, 596};
    constexpr int kTop = 53;
    for (const int x : stem_xs) {
        for (int y = kTop; y <= kTop + 70; ++y) {
            for (int dx = 0; dx < 2; ++dx) {
                canvas.set(x - 1 + dx, y);
                ink_float.at<float>(y, x - 1 + dx) = 0.9f;
            }
        }
    }
    for (std::size_t pair = 0; pair < stem_xs.size(); pair += 2) {
        for (int x = stem_xs[pair]; x <= stem_xs[pair + 1]; ++x) {
            for (int y = kTop; y <= kTop + 10; ++y) {
                canvas.set(x, y);
                // 中间 1px 是浅谷：二值仍算墨，灰度掉到 0.35。
                ink_float.at<float>(y, x) = (y == kTop + 5) ? 0.35f : 0.9f;
            }
        }
    }
    cv::Mat binary(ThickCanvas::kHeight, ThickCanvas::kWidth, CV_8U, canvas.ink.data());
    std::vector<measure::Stem> stems;
    for (const int x : stem_xs) {
        stems.push_back(thick_stem(x, kTop));
    }
    std::vector<measure::BeamMark> beams;
    detail::detect_beams(binary, ink_float, 21.0, std::vector<float>{}, stems,
                         measure::StaffSymbolOptions::Beams{}, beams);
    REQUIRE(beams.size() == 4);
    for (const measure::Stem& stem : stems) {
        CHECK(stem.beam_layers == 2);
    }
}

// 灰度补层只在梁带自身厚度内数峰：旧窗口在带上下各多留 1–2px，斜梁下缘贴谱线时会把下方
// 谱线当成第二个峰，把单梁读成两层（M41/M5 实测单梁误补成 16 分）。
TEST_CASE("beam: 灰度补层不把紧邻梁带的谱线算成第二层", "[measure][staff][beam]") {
    cv::Mat ink_float(40, 40, CV_32F, cv::Scalar(0.0f));
    for (int y = 10; y <= 29; ++y) {
        ink_float.at<float>(y, 20) = (y == 25) ? 0.5f : 0.9f; // 25 行是梁与谱线间浅谷
    }
    const detail::Band band{
        .x0 = 0, .x1 = 39, .a = 0.0, .b = 17.5, .vertical_thickness = 15.0, .thickness = 15.0};
    CHECK(detail::profile_at(ink_float, band, 20.0) == 1);
}

// 贴着谱线的部分第二层梁（M27/M45/M57 形态）：4px 谱线细 run 曾满足旧预筛（0.5×thickness_min）
// 被当成 layer0，把真梁挤到 layer1 且中位厚被稀释成 4px，整个第二层被拒。压在已知谱线上的
// 细 run 不再入层后，部分第二层梁保留为 2 层。
TEST_CASE("beam: 贴着谱线的部分第二层梁不被谱线细 run 挤掉", "[measure][staff][beam]") {
    ThickCanvas canvas;
    const std::vector<int> stem_xs{100, 220};
    constexpr int kStemTop = 50;
    constexpr int kStemBottom = 150;
    constexpr int kBeamTop = 136;
    constexpr int kPartialLeft = 170;
    auto fill = [&canvas](int x0, int x1, int y0, int y1) {
        for (int x = x0; x <= x1; ++x) {
            for (int y = y0; y <= y1; ++y) {
                canvas.set(x, y);
            }
        }
    };
    for (const int x : stem_xs) {
        fill(x - 1, x, kStemTop, kStemBottom);
    }
    fill(100, 220, kBeamTop, 150);     // 第一层梁 136..150
    fill(kPartialLeft, 220, 117, 131); // 部分第二层梁，顶上压着谱线 117..120
    fill(60, 220, 117, 120);
    cv::Mat binary(ThickCanvas::kHeight, ThickCanvas::kWidth, CV_8U, canvas.ink.data());
    std::vector<measure::Stem> stems;
    for (const int x : stem_xs) {
        measure::Stem stem;
        stem.x = static_cast<float>(x);
        stem.up = false;
        stem.y_top = static_cast<float>(kStemTop);
        stem.y_bottom = static_cast<float>(kStemBottom);
        stem.box = common::Rect{x - 1, kStemTop, 2, kStemBottom - kStemTop};
        stems.push_back(stem);
    }
    const std::vector<measure::Stem> base_stems = stems;
    std::vector<measure::BeamMark> beams;
    detail::detect_beams(binary, 30.0, std::vector<float>{118.0f}, stems,
                         measure::StaffSymbolOptions::Beams{}, beams);
    REQUIRE(beams.size() == 2);
    CHECK(stems[0].beam_layers == 1);
    CHECK(stems[1].beam_layers == 2);

    // T35：贴线细 run 门是具名 options，默认 1.0×/0.10deg 即原行为。比例降到 0.5×（=预筛下界）、
    // 或 tol=0（谱线不在判线容差内）都会让 4px 谱线 run 入层，把第二层挤掉（1 条梁）。
    const auto beam_count = [&](const measure::StaffSymbolOptions::Beams& options) {
        std::vector<measure::Stem> variant_stems = base_stems;
        std::vector<measure::BeamMark> variant_beams;
        detail::detect_beams(binary, 30.0, std::vector<float>{118.0f}, variant_stems, options,
                             variant_beams);
        return variant_beams.size();
    };
    CHECK(beam_count(measure::StaffSymbolOptions::Beams{}) == 2);
    {
        measure::StaffSymbolOptions::Beams options;
        options.on_staff_line_thin_ratio = 0.5;
        CHECK(beam_count(options) == 1);
    }
    {
        measure::StaffSymbolOptions::Beams options;
        options.on_staff_line_thin_ratio = 0.75;
        CHECK(beam_count(options) == 2);
    }
    {
        measure::StaffSymbolOptions::Beams options;
        options.on_staff_line_tol_deg = 0.0;
        CHECK(beam_count(options) == 1);
    }
}

// Beams::max_layers 必须真正约束 pair 扫描：4 层分离梁（每层 5px、层间 5px 空白）在默认 options
// 下只扫到默认 3 层（3 bands）；max_layers=4 时第 4 层也进入层列（4 bands）；max_layers=1 时
// 只剩 1 层；max_layers=0 与负值（按 0 处理）不产出候选。
// 层间距取 5px：4 层末行 y=74 仍在 deg17 的 scan_max=37px 扫描窗口内。
// 走二值入口（ink_float 为空），gray_profile_layers 直接返回 0，不会用灰度补层掩盖上限。
TEST_CASE("beam: Beams::max_layers 限制 pair 扫描层数", "[measure][staff][beam]") {
    ThickCanvas canvas;
    constexpr int kStemLeft = 120;
    constexpr int kStemRight = 240;
    constexpr int kTop = 40;
    constexpr int kBeamThickness = 5;
    constexpr int kLayerGap = 5; // 两层梁之间的空白行数
    constexpr double kDeg = 17.0;
    for (int layer = 0; layer < 4; ++layer) {
        const int top = kTop + layer * (kBeamThickness + kLayerGap);
        for (int x = kStemLeft; x <= kStemRight; ++x) {
            for (int y = top; y < top + kBeamThickness; ++y) {
                canvas.set(x, y);
            }
        }
    }
    for (const int x : {kStemLeft, kStemRight}) {
        for (int dx = 0; dx < 2; ++dx) {
            for (int y = kTop; y <= kTop + 70; ++y) {
                canvas.set(x - 1 + dx, y);
            }
        }
    }
    cv::Mat binary(ThickCanvas::kHeight, ThickCanvas::kWidth, CV_8U, canvas.ink.data());

    std::vector<measure::Stem> stems;
    auto run = [&binary, &stems](const measure::StaffSymbolOptions::Beams& options) {
        stems = {thick_stem(kStemLeft, kTop), thick_stem(kStemRight, kTop)};
        std::vector<measure::BeamMark> beams;
        detail::detect_beams(binary, kDeg, std::vector<float>{}, stems, options, beams);
        return beams;
    };
    auto layers_of = [](const std::vector<measure::BeamMark>& beams) {
        std::vector<int> layers;
        layers.reserve(beams.size());
        for (const measure::BeamMark& beam : beams) {
            layers.push_back(beam.layer);
        }
        std::sort(layers.begin(), layers.end());
        return layers;
    };

    const std::vector<measure::BeamMark> default_beams = run(measure::StaffSymbolOptions::Beams{});
    CHECK(layers_of(default_beams) == std::vector<int>{1, 2, 3});
    for (const measure::Stem& stem : stems) {
        CHECK(stem.beam_layers == 3);
    }

    measure::StaffSymbolOptions::Beams four_layers;
    four_layers.max_layers = 4;
    const std::vector<measure::BeamMark> four_beams = run(four_layers);
    CHECK(layers_of(four_beams) == std::vector<int>{1, 2, 3, 4});
    for (const measure::Stem& stem : stems) {
        CHECK(stem.beam_layers == 4);
    }

    measure::StaffSymbolOptions::Beams one_layer;
    one_layer.max_layers = 1;
    const std::vector<measure::BeamMark> one_beams = run(one_layer);
    REQUIRE(one_beams.size() == 1);
    CHECK(one_beams[0].layer == 1);
    for (const measure::Stem& stem : stems) {
        CHECK(stem.beam_layers == 1);
    }

    for (const int max_layers : {0, -1}) {
        measure::StaffSymbolOptions::Beams no_layers;
        no_layers.max_layers = max_layers;
        const std::vector<measure::BeamMark> no_beams = run(no_layers);
        CHECK(no_beams.empty());
        for (const measure::Stem& stem : stems) {
            CHECK(stem.beam_layers == 0);
        }
    }
}
