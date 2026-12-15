// 回归：P 归一化到 deg≈30 后，合并相邻 pair 梁带时曾用固定 2px 折算符干宽（2/30 被夹到
// 0.08deg 下限），比实测符干宽（4px/30≈0.133deg）窄，梁厚/符干宽比闸把同层相邻带全部拒掉，
// 梁数从 255 涨到 592（staff_gallery bar12/22）。这里用 deg=30 + 实测符干宽的合成小格验证
// 同层相邻 pair 带能合并成一条。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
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

constexpr double kDeg = 30.0;
constexpr int kWidth = 400;
constexpr int kHeight = 260;
// 梁厚 15px = 0.5deg：与 deg30 实测一致，正是旧 2px 符干宽（0.08deg）下 ratio 闸误判的值。
constexpr int kThickness = 15;
constexpr int kLayerGap = 15; // < max_stack_gap_deg(0.6)×deg=18
constexpr int kStemWidth = 4; // 符干框宽 4px → 0.133deg，在 [0.08, 0.15] 档内

struct Canvas {
    std::vector<uint8_t> ink = std::vector<uint8_t>(static_cast<std::size_t>(kWidth) * kHeight, 0);

    void set(int x, int y) {
        if (x >= 0 && x < kWidth && y >= 0 && y < kHeight) {
            ink[static_cast<std::size_t>(y) * kWidth + static_cast<std::size_t>(x)] = 1;
        }
    }
};

// 四个符干自由端共线：y = 100 - 0.1*(x-60)，相邻符干 x 间隔 80px。
int beam_line_y(int x) {
    return 100 - static_cast<int>(std::lround(0.1 * static_cast<double>(x - 60)));
}

measure::Stem make_stem(int x) {
    measure::Stem stem;
    stem.x = static_cast<float>(x);
    stem.up = true;
    stem.y_top = static_cast<float>(beam_line_y(x));
    stem.y_bottom = stem.y_top + 70.0f;
    stem.box = common::Rect{x - kStemWidth / 2, static_cast<int>(stem.y_top), kStemWidth, 70};
    return stem;
}

} // namespace

TEST_CASE("beam: deg30 下同层相邻 pair 梁带合并为一条", "[measure][staff][beam]") {
    Canvas canvas;
    std::vector<int> stem_xs{60, 140, 220, 300};
    for (const int x : stem_xs) {
        const int top = beam_line_y(x);
        for (int y = top; y <= top + 70; ++y) {
            for (int dx = 0; dx < kStemWidth; ++dx) {
                canvas.set(x - kStemWidth / 2 + dx, y);
            }
        }
    }
    // 两层梁横跨全部四个符干：每对相邻符干各自扫出同层带，合并后应只剩 2 条。
    for (int x = stem_xs.front(); x <= stem_xs.back(); ++x) {
        const int line = beam_line_y(x);
        for (int layer = 0; layer < 2; ++layer) {
            const int top = line + layer * (kThickness + kLayerGap);
            for (int y = top; y < top + kThickness; ++y) {
                canvas.set(x, y);
            }
        }
    }
    cv::Mat binary(kHeight, kWidth, CV_8U, canvas.ink.data());
    std::vector<measure::Stem> stems;
    for (const int x : stem_xs) {
        stems.push_back(make_stem(x));
    }
    std::vector<measure::BeamMark> beams;
    detail::detect_beams(binary, kDeg, std::vector<float>{}, stems,
                         measure::StaffSymbolOptions::Beams{}, beams);
    REQUIRE(beams.size() == 2);
    for (const measure::BeamMark& beam : beams) {
        CHECK(beam.stems.size() == 4);
        // 合并后一条带横跨全部四根符干（~240px），而不是每对各自 ~80px 的带。
        CHECK(beam.quad[1].x - beam.quad[0].x >= 220.0f);
        CHECK(beam.quad[0].x <= 70.0f);
        CHECK(beam.quad[1].x >= 290.0f);
    }
    std::vector<int> layers;
    for (const measure::BeamMark& beam : beams) {
        layers.push_back(beam.layer);
    }
    std::sort(layers.begin(), layers.end());
    CHECK(layers == std::vector<int>{1, 2});
    for (const measure::Stem& stem : stems) {
        CHECK(stem.beam_layers == 2);
    }
}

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

namespace {

constexpr double kMergeDeg = 30.0;
constexpr int kBandCanvasWidth = 220;
constexpr int kBandCanvasHeight = 140;

// 直接构造 merge_bands 的输入带：水平梁带，逐列同厚，coverage 由 fill_band_ink 保证。
detail::beam::Band horizontal_band(int x0, int x1, int top, int bottom, std::vector<int> sources) {
    detail::beam::Band band;
    band.x0 = x0;
    band.x1 = x1;
    band.width = x1 - x0 + 1;
    band.a = 0.0;
    band.b = 0.5 * static_cast<double>(top + bottom);
    band.vertical_thickness = static_cast<double>(bottom - top + 1);
    band.thickness = static_cast<double>(bottom - top + 1);
    band.sources = std::move(sources);
    band.columns.reserve(static_cast<std::size_t>(band.width));
    for (int x = x0; x <= x1; ++x) {
        detail::beam::LayerColumn column;
        column.x = x;
        column.top = top;
        column.bottom = bottom;
        column.thickness = bottom - top + 1;
        band.columns.push_back(column);
    }
    return band;
}

void fill_band_ink(cv::Mat& binary, int x0, int x1, int top, int bottom) {
    for (int x = x0; x <= x1; ++x) {
        for (int y = top; y <= bottom; ++y) {
            binary.at<uint8_t>(y, x) = 1;
        }
    }
}

detail::beam::BeamAdaptive merge_adaptive(double slope_tol) {
    detail::beam::BeamAdaptive adaptive;
    adaptive.min_width_px = 5;
    adaptive.slope_tol = slope_tol;
    adaptive.thickness_min_px = 7.5;
    adaptive.thickness_max_px = 24.0;
    adaptive.stem_width_deg = 0.08;
    return adaptive;
}

} // namespace

// B5：旧 merge_bands 按上游 pair 枚举顺序找 merged 里第一个可合并目标；输入乱序时
// [seg2, seg0, seg1] 只把 seg1 并与 seg2，得到 2 条带。新实现先按 x 排序再只与 x 相邻
// 的带链式合并，乱序/有序输入都应得到一条 [20,200] 且 sources 按 x 排列。
TEST_CASE("beam: merge_bands 按 x 排序链式合并乱序的三段相邻梁带", "[measure][staff][beam]") {
    cv::Mat binary = cv::Mat::zeros(kBandCanvasHeight, kBandCanvasWidth, CV_8U);
    fill_band_ink(binary, 20, 80, 95, 105);
    fill_band_ink(binary, 80, 140, 95, 105);
    fill_band_ink(binary, 140, 200, 95, 105);
    auto run = [&binary](std::vector<detail::beam::Band> bands,
                         detail::beam::BeamAdaptive& adaptive) {
        detail::beam::merge_bands(bands, binary, kMergeDeg, measure::StaffSymbolOptions::Beams{},
                                  adaptive, 0.08);
        return bands;
    };

    detail::beam::BeamAdaptive shuffled_adaptive = merge_adaptive(0.25);
    const std::vector<detail::beam::Band> shuffled =
        run({horizontal_band(140, 200, 95, 105, {2}), horizontal_band(20, 80, 95, 105, {0}),
             horizontal_band(80, 140, 95, 105, {1})},
            shuffled_adaptive);
    REQUIRE(shuffled.size() == 1);
    CHECK(shuffled.front().x0 == 20);
    CHECK(shuffled.front().x1 == 200);
    CHECK(shuffled.front().sources == std::vector<int>{0, 1, 2});
    CHECK(shuffled_adaptive.rej_slope == 0);
    CHECK(shuffled_adaptive.rej_thickness == 0);
    CHECK(shuffled_adaptive.rej_columns == 0);

    // 确定性：相同几何的有序输入与乱序输入得到同一结果。
    detail::beam::BeamAdaptive ordered_adaptive = merge_adaptive(0.25);
    const std::vector<detail::beam::Band> ordered =
        run({horizontal_band(20, 80, 95, 105, {0}), horizontal_band(80, 140, 95, 105, {1}),
             horizontal_band(140, 200, 95, 105, {2})},
            ordered_adaptive);
    REQUIRE(ordered.size() == 1);
    CHECK(ordered.front().x0 == shuffled.front().x0);
    CHECK(ordered.front().x1 == shuffled.front().x1);
    CHECK(ordered.front().sources == shuffled.front().sources);
    CHECK(ordered_adaptive.rej_slope == 0);
}

// B5：旧实现对 C 先试 merged 起点的 A，A+C 被斜率闸拒后 break，可成功的 B+C 永远试不到；
// A+B 被拒时 A、B 保留。新实现按 x 排序后从最近的相邻带 B 试起：B+C 合并成功，A 独立
// 保留（失败继续），拒因只记斜率 1 次、不因非相邻 A+C 重试而重复计数。
TEST_CASE("beam: merge_bands 相邻候选被拒后继续尝试可合并的相邻带", "[measure][staff][beam]") {
    cv::Mat binary = cv::Mat::zeros(kBandCanvasHeight, kBandCanvasWidth, CV_8U);
    fill_band_ink(binary, 20, 100, 95, 105);  // A：薄梁 11px
    fill_band_ink(binary, 60, 140, 90, 109);  // B：厚梁 20px，与 A 重叠 60..100
    fill_band_ink(binary, 100, 180, 90, 109); // C：厚梁 20px，与 B 重叠 100..140
    std::vector<detail::beam::Band> bands = {
        horizontal_band(20, 100, 95, 105, {0}),
        horizontal_band(60, 140, 90, 109, {1}),
        horizontal_band(100, 180, 90, 109, {2}),
    };
    detail::beam::BeamAdaptive adaptive = merge_adaptive(0.05);
    detail::beam::merge_bands(bands, binary, kMergeDeg, measure::StaffSymbolOptions::Beams{},
                              adaptive, 0.08);
    REQUIRE(bands.size() == 2);
    CHECK(bands[0].x0 == 20);
    CHECK(bands[0].x1 == 100);
    CHECK(bands[0].sources == std::vector<int>{0});
    CHECK(bands[1].x0 == 60);
    CHECK(bands[1].x1 == 180);
    CHECK(bands[1].sources == std::vector<int>{1, 2});
    CHECK(adaptive.rej_slope == 1);
}
