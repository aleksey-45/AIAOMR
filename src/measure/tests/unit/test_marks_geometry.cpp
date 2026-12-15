// marks 内部几何 helper（connector/slide 共用）：clamp/外扩/抹框/横梁框的边界语义。
// 负坐标、越界、退化区间与空 rect 的结果是历史行为，逐条钉住，防止无意换成 common 的近似 helper。
#include <array>
#include <cstdint>

#include "catch_amalgamated.hpp"

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "../../staff/marks/geometry.hpp"

namespace common = aiaomr::common;
namespace measure = aiaomr::measure;
namespace detail = aiaomr::measure::detail::staff;

namespace {

void expect_rect(const common::Rect& rect, int x, int y, int width, int height, const char* label) {
    INFO(label);
    CHECK(rect.x == x);
    CHECK(rect.y == y);
    CHECK(rect.width == width);
    CHECK(rect.height == height);
}

measure::BeamMark make_beam(const std::array<common::PointF, 4>& quad) {
    measure::BeamMark beam;
    beam.quad = quad;
    return beam;
}

int nonzero_count(const cv::Mat& mat) {
    int count = 0;
    for (int y = 0; y < mat.rows; ++y) {
        for (int x = 0; x < mat.cols; ++x) {
            if (mat.at<uint8_t>(y, x) != 0) {
                ++count;
            }
        }
    }
    return count;
}

} // namespace

TEST_CASE("marks geometry: clamp_rect 夹到图像且保留退化 rect 的原点",
          "[measure][staff][marks][geometry]") {
    expect_rect(detail::clamp_rect(1, 2, 9, 8, 10, 10), 1, 2, 8, 6, "画内");
    expect_rect(detail::clamp_rect(-5, -3, 4, 6, 10, 10), 0, 0, 4, 6, "负坐标裁掉");
    expect_rect(detail::clamp_rect(6, 7, 15, 20, 10, 10), 6, 7, 4, 3, "右/下越界裁掉");

    // 完全越界：原点夹到画边、宽高为 0，blank_rect 视为空矩形。
    const common::Rect outside = detail::clamp_rect(12, 12, 20, 20, 10, 10);
    expect_rect(outside, 10, 10, 0, 0, "完全越界");
    CHECK(outside.empty());

    // 反转区间：保留夹取后的原点与未反转方向的高度（common::clamp 会返回 {0,0,0,0}）。
    const common::Rect inverted = detail::clamp_rect(8, 2, 3, 6, 10, 10);
    expect_rect(inverted, 8, 2, 0, 4, "x 反转");
    CHECK(inverted.empty());

    // 零尺寸图像全部夹到 0；整图覆盖夹到画幅。
    expect_rect(detail::clamp_rect(-1, -1, 2, 2, 0, 0), 0, 0, 0, 0, "零尺寸图像");
    expect_rect(detail::clamp_rect(-1, -1, 11, 11, 10, 10), 0, 0, 10, 10, "整图");
}

TEST_CASE("marks geometry: expanded 外扩 1px 并夹到边界，空 rect 保留 2x2 语义",
          "[measure][staff][marks][geometry]") {
    expect_rect(detail::expanded(common::Rect{10, 20, 4, 5}, 40, 50), 9, 19, 6, 7, "画内");
    expect_rect(detail::expanded(common::Rect{-2, -2, 6, 6}, 10, 10), 0, 0, 5, 5, "左/上越界");
    expect_rect(detail::expanded(common::Rect{8, 8, 4, 4}, 10, 10), 7, 7, 3, 3, "右/下越界");
    expect_rect(detail::expanded(common::Rect{-20, -20, 4, 4}, 10, 10), 0, 0, 0, 0, "左外");
    expect_rect(detail::expanded(common::Rect{20, 20, 4, 4}, 10, 10), 10, 10, 0, 0, "右外");

    // 空 rect 外扩成围绕其原点的 2x2 框（历史行为）；整框在画外也夹成空矩形。
    // common::expand 对空 rect 原样返回、对画外整框可能给出负宽高，不能替换。
    expect_rect(detail::expanded(common::Rect{5, 5, 0, 0}, 10, 10), 4, 4, 2, 2, "空 rect");
}

TEST_CASE("marks geometry: beam_box 取 floor/ceil 外接框再外扩并夹取",
          "[measure][staff][marks][geometry]") {
    const std::array<common::PointF, 4> quad = {
        common::PointF{10.2f, 20.7f}, common::PointF{30.1f, 20.7f}, common::PointF{30.1f, 24.2f},
        common::PointF{10.2f, 24.2f}};
    const measure::BeamMark beam = make_beam(quad);
    // floor/ceil 后 left=10 right=31 top=20 bottom=25 → [9,33)×[19,27)。
    expect_rect(detail::beam_box(beam, 50, 40), 9, 19, 24, 8, "画内");

    // quad 首点不在最左/最上时结果不变。
    const std::array<common::PointF, 4> shuffled = {
        common::PointF{30.1f, 24.2f}, common::PointF{10.2f, 20.7f}, common::PointF{30.1f, 20.7f},
        common::PointF{10.2f, 24.2f}};
    expect_rect(detail::beam_box(make_beam(shuffled), 50, 40), 9, 19, 24, 8, "顺序无关");

    // 负坐标：floor/ceil 方向保持（left=-4 right=7 top=-3 bottom=4）再夹到画内。
    const std::array<common::PointF, 4> negative = {
        common::PointF{-3.5f, -2.2f}, common::PointF{6.2f, -0.1f}, common::PointF{6.2f, 3.7f},
        common::PointF{-3.5f, 1.4f}};
    expect_rect(detail::beam_box(make_beam(negative), 20, 20), 0, 0, 9, 6, "负坐标");

    // 右/下越界：x1/y1 夹到画幅。
    const std::array<common::PointF, 4> crossing = {
        common::PointF{46.3f, 34.6f}, common::PointF{55.2f, 34.6f}, common::PointF{55.2f, 44.4f},
        common::PointF{46.3f, 44.4f}};
    expect_rect(detail::beam_box(make_beam(crossing), 50, 40), 45, 33, 5, 7, "右/下越界");

    // 完全在画外：空矩形。
    const std::array<common::PointF, 4> outside = {
        common::PointF{60.5f, 50.5f}, common::PointF{70.2f, 50.5f}, common::PointF{70.2f, 55.2f},
        common::PointF{60.5f, 55.2f}};
    expect_rect(detail::beam_box(make_beam(outside), 50, 40), 50, 40, 0, 0, "完全画外");

    // 整数点落在 (7,2)：floor=ceil，右/下各多收 1px（[6,9)×[1,4)）。
    const std::array<common::PointF, 4> point = {
        common::PointF{7.0f, 2.0f}, common::PointF{7.0f, 2.0f}, common::PointF{7.0f, 2.0f},
        common::PointF{7.0f, 2.0f}};
    expect_rect(detail::beam_box(make_beam(point), 20, 20), 6, 1, 3, 3, "整数点");
}

TEST_CASE("marks geometry: blank_rect 只清给定区域且空 rect 不改图",
          "[measure][staff][marks][geometry]") {
    cv::Mat ink(10, 12, CV_8UC1, cv::Scalar(255));
    detail::blank_rect(ink, common::Rect{2, 3, 4, 5});
    for (int y = 0; y < ink.rows; ++y) {
        for (int x = 0; x < ink.cols; ++x) {
            const bool inside = x >= 2 && x < 6 && y >= 3 && y < 8;
            INFO("x=" << x << " y=" << y);
            CHECK((ink.at<uint8_t>(y, x) == 0) == inside);
        }
    }
    CHECK(nonzero_count(ink) == 10 * 12 - 4 * 5);

    cv::Mat untouched(10, 12, CV_8UC1, cv::Scalar(255));
    detail::blank_rect(untouched, common::Rect{2, 3, 0, 5});
    detail::blank_rect(untouched, common::Rect{2, 3, 4, 0});
    detail::blank_rect(untouched, common::Rect{9, 9, 0, 0});
    CHECK(nonzero_count(untouched) == 10 * 12);

    // expanded/beam_box 的结果可直接交给 blank_rect：边界夹取后不越界。
    cv::Mat left_edge(5, 5, CV_8UC1, cv::Scalar(255));
    detail::blank_rect(left_edge, detail::expanded(common::Rect{-2, -2, 3, 3}, 5, 5));
    CHECK(left_edge.at<uint8_t>(0, 0) == 0);
    CHECK(left_edge.at<uint8_t>(1, 1) == 0);
    CHECK(left_edge.at<uint8_t>(0, 2) == 255);
    CHECK(left_edge.at<uint8_t>(2, 0) == 255);

    cv::Mat right_edge(5, 5, CV_8UC1, cv::Scalar(255));
    detail::blank_rect(right_edge, detail::expanded(common::Rect{3, 3, 4, 4}, 5, 5));
    CHECK(right_edge.at<uint8_t>(2, 2) == 0);
    CHECK(right_edge.at<uint8_t>(4, 4) == 0);
    CHECK(right_edge.at<uint8_t>(1, 2) == 255);
    CHECK(right_edge.at<uint8_t>(2, 1) == 255);

    const std::array<common::PointF, 4> negative = {
        common::PointF{-3.5f, -2.2f}, common::PointF{6.2f, -0.1f}, common::PointF{6.2f, 3.7f},
        common::PointF{-3.5f, 1.4f}};
    cv::Mat beam_ink(20, 20, CV_8UC1, cv::Scalar(255));
    detail::blank_rect(beam_ink, detail::beam_box(make_beam(negative), 20, 20));
    CHECK(beam_ink.at<uint8_t>(0, 8) == 0);
    CHECK(beam_ink.at<uint8_t>(5, 8) == 0);
    CHECK(beam_ink.at<uint8_t>(0, 9) == 255);
    CHECK(beam_ink.at<uint8_t>(6, 0) == 255);
}
