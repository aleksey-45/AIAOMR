// TAB 谱号 "TAB"（竖排三字母）左裁检测：系统首格的 tab 行必须裁掉谱号字样，measure 只读品数。
#include "catch_amalgamated.hpp"

#include <cstdint>
#include <vector>

#include "../support.hpp"
#include "../../internal/image.hpp"
#include "../../internal/system_detect.hpp"

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace common = aiaomr::common;

namespace {

constexpr uint8_t kPaper = 255;
constexpr uint8_t kInk = 0;
constexpr int kWidth = 300;
constexpr int kHeight = 120;
const std::vector<float> kTabLines{40.0f, 60.0f, 80.0f, 100.0f};

void plot_block(detail::Gray& gray, int x0, int x1, int y0, int y1) {
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
}

void plot_tab_lines(detail::Gray& gray) {
    for (const float line : kTabLines) {
        const int y = static_cast<int>(line);
        for (int x = 0; x < gray.width; ++x) {
            skeleton::test_support::plot(gray, x, y, kInk);
        }
    }
}

// "TAB" 三字母：竖排三块，纵向跨度 44px ≈ 2.2×弦距（弦距 20）。
void plot_tab_clef(detail::Gray& gray, int x0) {
    plot_block(gray, x0, x0 + 12, 30, 43);
    plot_block(gray, x0, x0 + 12, 45, 58);
    plot_block(gray, x0, x0 + 12, 60, 73);
}

detail::Gray make_gray() {
    detail::Gray gray = skeleton::test_support::blank_page(kWidth, kHeight, kPaper);
    plot_tab_lines(gray);
    return gray;
}

}  // namespace

TEST_CASE("skeleton tab clef: 竖排字母被识别并裁到首音之前", "[skeleton][crop]") {
    detail::Gray gray = make_gray();
    plot_tab_clef(gray, 20);
    plot_block(gray, 50, 60, 46, 58);  // 首音数字（高 13 < 2×弦距）
    const common::Rect box{0, 0, kWidth, kHeight};
    const int cut = detail::tab_clef_cut_x(gray, 128.0, box, kTabLines);
    CHECK(cut > 32);   // 谱号右缘之后
    CHECK(cut < 50);   // 首音数字之前
}

TEST_CASE("skeleton tab clef: 无谱号时不裁", "[skeleton][crop]") {
    detail::Gray gray = make_gray();
    plot_block(gray, 50, 60, 42, 58);
    const common::Rect box{0, 0, kWidth, kHeight};
    CHECK(detail::tab_clef_cut_x(gray, 128.0, box, kTabLines) == 0);
}

TEST_CASE("skeleton tab clef: 小节线/横向两位品数不误判", "[skeleton][crop]") {
    detail::Gray gray = make_gray();
    // 细高小节线：宽度 2 < 最小字形宽，不触发。
    plot_block(gray, 20, 21, 18, 64);
    // 横向两位品数：高 17，纵向跨度不够。
    plot_block(gray, 40, 50, 42, 58);
    plot_block(gray, 54, 64, 42, 58);
    const common::Rect box{0, 0, kWidth, kHeight};
    CHECK(detail::tab_clef_cut_x(gray, 128.0, box, kTabLines) == 0);
}
