// 多小节休止误判回归：谱线光栅/beam/音符簇不能冒充粗条；号差不能单独补 count_digit。
#include "catch_amalgamated.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "aiaomr/skeleton/api.hpp"
#include "../../internal.hpp"

// 该测试目标不链 opencv 头（printed_chain.hpp 会拉 <opencv2/core.hpp>），这里只声明用到的
// 两个内部入口；签名与 src/skeleton/system/printed_chain.hpp 保持一致。
namespace aiaomr::skeleton::detail::printed {
bool has_multirest_bar(const Gray& gray, double cut, const SystemCore& system,
                       const common::Rect& box, bool video_scale,
                       const SkeletonThresholds& thresholds);
void validate_printed_chain(PrintedChain& chain, const std::vector<bool>& has_bar,
                            const std::vector<common::Rect>& boxes, const SystemCore& system);
}  // namespace aiaomr::skeleton::detail::printed

namespace skeleton = aiaomr::skeleton;
namespace detail = aiaomr::skeleton::detail;
namespace printed = aiaomr::skeleton::detail::printed;
namespace common = aiaomr::common;

namespace {

constexpr uint8_t kPaper = 250;
constexpr uint8_t kInk = 60;
constexpr int kWidth = 360;
constexpr double kDeg = 20.0;
constexpr int kStaffTop = 100;

detail::Gray blank_page(int height) {
    detail::Gray gray;
    gray.width = kWidth;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(kWidth) * static_cast<std::size_t>(height),
                       kPaper);
    return gray;
}

void plot(detail::Gray& gray, int x, int y) {
    if (x < 0 || y < 0 || x >= gray.width || y >= gray.height) {
        return;
    }
    gray.pixels[static_cast<std::size_t>(y) * kWidth + static_cast<std::size_t>(x)] = kInk;
}

void fill(detail::Gray& gray, int x0, int y0, int x1, int y1) {
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            plot(gray, x, y);
        }
    }
}

// V 视频谱线光栅：3–4 px 厚（旧 0.15deg 厚度闸会把这种光栅当成多小节休止粗条）。
void draw_thick_staff(detail::Gray& gray, int thickness) {
    for (int line = 0; line < 5; ++line) {
        const int y = kStaffTop + line * static_cast<int>(kDeg);
        fill(gray, 0, y, gray.width - 1, y + thickness - 1);
    }
}

detail::SystemCore make_system() {
    detail::SystemCore system;
    system.page = 0;
    system.deg = static_cast<float>(kDeg);
    for (int line = 0; line < 5; ++line) {
        system.staff_lines.push_back(static_cast<float>(kStaffTop + line * kDeg));
    }
    return system;
}

const common::Rect kBox{70, 90, 200, 110};

skeleton::SkeletonThresholds thresholds() {
    return skeleton::SkeletonThresholds{};
}

}  // namespace

TEST_CASE("multirest: 只有厚谱线光栅时不算粗条", "[skeleton][multirest]") {
    detail::Gray gray = blank_page(240);
    draw_thick_staff(gray, /*thickness=*/4);   // 4/20 = 0.20 deg，旧 0.15 闸会误判
    const detail::SystemCore system = make_system();
    CHECK_FALSE(printed::has_multirest_bar(gray, 190.0, system, kBox, /*video_scale=*/true,
                                           thresholds()));
}

TEST_CASE("multirest: 粗条厚度门按实测谱线光栅厚度归一化（P/V 共用）",
          "[skeleton][multirest]") {
    // 同一根 8px=0.4deg 粗条：谱线光栅 2px 时 3×线厚=0.3deg 应通过；光栅 6px 时
    // 3×线厚=0.6deg，应被厚度门拒掉（不再依赖 video_scale 的两套固定 deg 门）。
    {
        detail::Gray gray = blank_page(240);
        draw_thick_staff(gray, /*thickness=*/2);
        fill(gray, 80, 148, 260, 155);
        const detail::SystemCore system = make_system();
        CHECK(printed::has_multirest_bar(gray, 190.0, system, kBox, /*video_scale=*/true,
                                         thresholds()));
    }
    {
        detail::Gray gray = blank_page(240);
        draw_thick_staff(gray, /*thickness=*/6);
        fill(gray, 80, 148, 260, 155);
        const detail::SystemCore system = make_system();
        CHECK_FALSE(printed::has_multirest_bar(gray, 190.0, system, kBox,
                                               /*video_scale=*/false, thresholds()));
    }
}

TEST_CASE("multirest: 实心粗条且跨度内无字形墨时判为多小节休止",
          "[skeleton][multirest]") {
    detail::Gray gray = blank_page(240);
    draw_thick_staff(gray, /*thickness=*/3);
    // 厚度 12px = 0.6deg，横跨 box 内 80% 以上，跨度内除谱线外无其他墨。
    fill(gray, 80, 146, 260, 157);
    const detail::SystemCore system = make_system();
    CHECK(printed::has_multirest_bar(gray, 190.0, system, kBox, /*video_scale=*/true,
                                     thresholds()));
}

TEST_CASE("multirest: 粗条跨度里有符头/符干墨迹时不判为多小节休止",
          "[skeleton][multirest]") {
    detail::Gray gray = blank_page(240);
    draw_thick_staff(gray, /*thickness=*/3);
    // 窄粗条 8px = 0.4deg（落在“需要字形墨兜底”的档），跨度内再插入符头+符干：
    // da_shi M18 的失败模式是“有音符的格被当成休止”，这里必须否掉。
    fill(gray, 80, 148, 260, 155);
    fill(gray, 148, 126, 170, 137);   // 符头
    fill(gray, 158, 122, 161, 146);   // 符干
    const detail::SystemCore system = make_system();
    CHECK_FALSE(printed::has_multirest_bar(gray, 190.0, system, kBox, /*video_scale=*/true,
                                           thresholds()));
}

TEST_CASE("multirest: 号差本身不能补 count_digit，只有强粗条证据才允许",
          "[skeleton][multirest]") {
    detail::PrintedChain chain;
    chain.boxes.resize(2);
    chain.boxes[0].printed = 20;
    chain.boxes[1].printed = 24;
    const std::vector<common::Rect> boxes = {kBox, common::Rect{270, 90, 80, 110}};
    const detail::SystemCore system = make_system();

    // 没有粗条证据：号差 4 只记 printed_jump_unexplained，不能补成多小节休止。
    std::vector<bool> no_bar(2, false);
    printed::validate_printed_chain(chain, no_bar, boxes, system);
    CHECK(chain.boxes[0].count_digit == 0);
    CHECK(chain.boxes[1].count_digit == 0);
    const bool jump_warning =
        std::any_of(chain.warnings.begin(), chain.warnings.end(), [](const skeleton::SkeletonWarning& warning) {
            return warning.code == "printed_jump_unexplained";
        });
    CHECK(jump_warning);

    // 只有强粗条证据（has_bar=true）时才允许用号差补计数。
    detail::PrintedChain with_bar;
    with_bar.boxes.resize(2);
    with_bar.boxes[0].printed = 20;
    with_bar.boxes[1].printed = 24;
    std::vector<bool> has_bar(2, false);
    has_bar[0] = true;
    printed::validate_printed_chain(with_bar, has_bar, boxes, system);
    CHECK(with_bar.boxes[0].count_digit == 4);
}
