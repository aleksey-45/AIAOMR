#include "catch_amalgamated.hpp"

#include <vector>

#include "aiaomr/common/api.hpp"

#include "../../internal.hpp"
#include "../../system/printed_chain.hpp"
#include "test_printed_chain_utils.hpp"

TEST_CASE("printed_chain: 多小节休止计数大字与号差自洽", "[skeleton][printed][countcase]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    draw_number(gray, 14, boxes[1].x);
    draw_number(gray, 22, boxes[2].x);
    draw_multirest(gray, 8, boxes[1]);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].printed == 14);
    CHECK(chain.boxes[2].printed == 22);
    CHECK(chain.boxes[1].count_digit == 8);
    CHECK(chain.boxes[1].reason.empty());
    CHECK(chain.boxes[2].count_digit == 0);
}


TEST_CASE("printed_chain: 没有休止粗条时不读计数大字", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    const int height = static_cast<int>(std::lround(2.4 * kDeg));
    const int width = std::max(1, (16 * height + 12) / 24);
    const int bottom = kStaffTop - static_cast<int>(std::lround(0.7 * kDeg));
    draw_digit(gray, 8, boxes[1].x + boxes[1].width / 2 - width / 2, bottom - height, height);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].count_digit == 0);
}


TEST_CASE("printed_chain: 计数与号差冲突只记原因", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    draw_number(gray, 14, boxes[1].x);
    draw_number(gray, 17, boxes[2].x);
    draw_multirest(gray, 8, boxes[1]);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].printed == 14);
    CHECK(chain.boxes[2].printed == 17);
    CHECK(chain.boxes[1].count_digit == 8);
    CHECK(chain.boxes[1].reason == "number_vs_count_mismatch");
    CHECK(has_warning(chain, "printed_count_mismatch"));
}


TEST_CASE("printed_chain: 休止粗条压在某条谱线上也能读计数", "[skeleton][printed]") {
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray);
    const std::vector<common::Rect> boxes = make_boxes(3);
    draw_number(gray, 14, boxes[1].x);
    draw_number(gray, 22, boxes[2].x);
    // 粗条中心压在第二条五线谱线上（旧实现会整行跳过谱线行，导致漏检）。
    draw_multirest(gray, 8, boxes[1], kStaffTop, kDeg, kStaffTop + kDeg);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain chain = detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(chain.boxes[1].count_digit == 8);
    CHECK(chain.boxes[1].reason.empty());
}


TEST_CASE("printed_chain: V 窄薄休止条用放宽的 V 粗条闸", "[skeleton][printed]") {
    constexpr int kVideoDeg = 17;
    detail::Gray gray = make_page();
    const detail::SystemCore system = make_system(gray, kStaffTop, kVideoDeg);
    std::vector<common::Rect> boxes;
    for (int index = 0; index < 3; ++index) {
        boxes.push_back(common::Rect{kStaffX0 + index * kCellWidth, kStaffTop - 3 * kVideoDeg,
                                     kCellWidth, 9 * kVideoDeg});
    }
    // 视频里休止条常被 header/播放头遮住一段：覆盖率 ~0.45（低于 P 的 0.50 闸）、
    // 厚 3px≈0.18deg（低于 P 的 0.20deg 闸），但应过 V 闸（0.40 / 0.15deg）。
    const int bar_top = kStaffTop + kVideoDeg / 2 - 1;
    fill_ink(gray, boxes[0].x + 4, bar_top, boxes[0].x + 4 + (boxes[0].width - 8) * 45 / 100,
             bar_top + 3);
    draw_number(gray, 1, boxes[0].x + 1.0 * kVideoDeg, 0.45, 1.20, kStaffTop, kVideoDeg);
    draw_number(gray, 9, boxes[1].x, 0.45, 1.20, kStaffTop, kVideoDeg);
    const int height = static_cast<int>(std::lround(2.4 * kVideoDeg));
    const int width = std::max(1, (16 * height + 12) / 24);
    const int bottom = kStaffTop - static_cast<int>(std::lround(0.7 * kVideoDeg));
    draw_digit(gray, 8, boxes[0].x + boxes[0].width / 2 - width / 2, bottom - height, height);
    const double cut = detail::adaptive_cut(gray);
    const detail::PrintedChain video_chain =
        detail::detect_printed_chain(gray, system, boxes, cut, true);
    CHECK(video_chain.boxes[0].count_digit == 8);
    // 同一张图按 P 尺度解释：字高 2.4deg 超出 P 计数/印刷号带，不应读出计数。
    const detail::PrintedChain p_chain =
        detail::detect_printed_chain(gray, system, boxes, cut, false);
    CHECK(p_chain.boxes[0].count_digit == 0);
}

// 真实页诊断：默认跳过（env 未设），只在显式给 assessment / 输出目录时跑。
// 写出的 JSON/PNG 只进 build/team/printed/out，供 overlay 人眼核对。
