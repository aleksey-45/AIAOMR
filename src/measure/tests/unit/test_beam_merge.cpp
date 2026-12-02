// 回归：P 归一化到 deg≈30 后，合并相邻 pair 梁带时曾用固定 2px 折算符干宽（2/30 被夹到
// 0.08deg 下限），比实测符干宽（4px/30≈0.133deg）窄，梁厚/符干宽比闸把同层相邻带全部拒掉，
// 梁数从 255 涨到 592（staff_gallery bar12/22）。这里用 deg=30 + 实测符干宽的合成小格验证
// 同层相邻 pair 带能合并成一条。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "catch_amalgamated.hpp"

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../staff/beam_scan.hpp"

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
    std::vector<uint8_t> ink =
        std::vector<uint8_t>(static_cast<std::size_t>(kWidth) * kHeight, 0);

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