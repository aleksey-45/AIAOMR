// WZNCC 公共核心回归：正/负相关、常量图、权重/掩码降权、退化输入、符头 ±2px 局部对齐与
// 边界。旧 head 逐行副本 oracle 已删（B6-2/DE-RESCUE 后只剩当前公式与 off-staff 证据路径），
// 改由公式不变量与边界行为覆盖；真实裁片上的符头检测见 test_head_scan_checks / staff fixture。
#include "catch_amalgamated.hpp"

#include <cstdint>

#include <opencv2/core.hpp>

#include "../../staff/head/internal.hpp"
#include "../../staff/wzncc.hpp"

namespace headscan = aiaomr::measure::detail::headscan;
namespace wzncc = aiaomr::measure::detail::wzncc;

namespace {

cv::Mat all_ones(int rows, int cols) {
    return cv::Mat(rows, cols, CV_32F, cv::Scalar(1.0f));
}

cv::Mat pattern(int rows, int cols) {
    cv::Mat out(rows, cols, CV_32F);
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < cols; ++x) {
            out.at<float>(y, x) = ((x + 2 * y) % 3 == 0) ? 1.0f : 0.0f;
        }
    }
    return out;
}

} // namespace

TEST_CASE("wzncc: 正/负相关、常量图与退化输入", "[measure][staff][wzncc]") {
    const cv::Mat templ = pattern(5, 7);
    const cv::Mat weight = all_ones(5, 7);
    CHECK(wzncc::weighted_zncc(templ, templ, weight) == Catch::Approx(1.0).margin(1e-12));

    cv::Mat inverted(5, 7, CV_32F);
    for (int y = 0; y < inverted.rows; ++y) {
        for (int x = 0; x < inverted.cols; ++x) {
            inverted.at<float>(y, x) = 1.0f - templ.at<float>(y, x);
        }
    }
    CHECK(wzncc::weighted_zncc(inverted, templ, weight) == Catch::Approx(-1.0).margin(1e-12));

    // 常量图两侧任一为零方差：分母 0 -> 0，不能返回 NaN。
    CHECK(wzncc::weighted_zncc(cv::Mat(5, 7, CV_32F, cv::Scalar(0.35f)), templ, weight) == 0.0);
    CHECK(wzncc::weighted_zncc(templ, cv::Mat(5, 7, CV_32F, cv::Scalar(0.60f)), weight) == 0.0);

    // 全权重 <= 1e-4 被跳过 -> Σw 为 0；只有一个像素有权重 -> 方差为 0。
    CHECK(wzncc::weighted_zncc(templ, templ, cv::Mat(5, 7, CV_32F, cv::Scalar(1e-5f))) == 0.0);
    cv::Mat single_weight = cv::Mat::zeros(5, 7, CV_32F);
    single_weight.at<float>(2, 3) = 1.0f;
    CHECK(wzncc::weighted_zncc(templ, templ, single_weight) == 0.0);

    // 空图/尺寸不一致/掩码尺寸不一致都返回 0，不越界读取。
    CHECK(wzncc::weighted_zncc(cv::Mat(), templ, weight) == 0.0);
    CHECK(wzncc::weighted_zncc(templ, cv::Mat(4, 7, CV_32F), weight) == 0.0);
    CHECK(wzncc::weighted_zncc(templ, templ, cv::Mat(5, 6, CV_32F)) == 0.0);
    const cv::Mat wrong_mask(4, 7, CV_8U, cv::Scalar(0));
    CHECK(wzncc::weighted_zncc(templ, templ, weight, &wrong_mask, 0.25) == 0.0);

    // 掩码把全部像素权重乘 0 -> 与全零权重同判为 0；乘 1 不改变分数。
    const cv::Mat all_mask(5, 7, CV_8U, cv::Scalar(255));
    CHECK(wzncc::weighted_zncc(templ, templ, weight, &all_mask, 0.0) == 0.0);
    CHECK(wzncc::weighted_zncc(templ, templ, weight, &all_mask, 1.0) ==
          Catch::Approx(1.0).margin(1e-12));
}

TEST_CASE("wzncc: 谱线掩码降权抑制污染区", "[measure][staff][wzncc]") {
    // 9x9 模板：中心 5x5 墨块；权重覆盖 [1..7] 区域，左两列是附着墨（如横穿符头的
    // 谱线/符干），不降权会把有墨区误判成低相关。
    cv::Mat templ = cv::Mat::zeros(9, 9, CV_32F);
    cv::Mat weight = cv::Mat::zeros(9, 9, CV_32F);
    for (int y = 1; y <= 7; ++y) {
        for (int x = 1; x <= 7; ++x) {
            weight.at<float>(y, x) = 1.0f;
        }
    }
    for (int y = 2; y <= 6; ++y) {
        for (int x = 2; x <= 6; ++x) {
            templ.at<float>(y, x) = 1.0f;
        }
    }
    cv::Mat ink = templ.clone();
    cv::Mat mask = cv::Mat::zeros(9, 9, CV_8U);
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x <= 1; ++x) {
            ink.at<float>(y, x) = 1.0f;
            mask.at<uint8_t>(y, x) = 255;
        }
    }
    const double unmasked = wzncc::weighted_zncc(ink, templ, weight);
    const double masked = wzncc::weighted_zncc(ink, templ, weight, &mask, 0.25);
    CHECK(masked > unmasked);
    CHECK(masked > 0.9);
}

TEST_CASE("wzncc: 符头 ±2px 局部对齐与边界", "[measure][staff][wzncc]") {
    const cv::Mat templ = pattern(9, 11);
    const cv::Mat weight = all_ones(9, 11);
    cv::Mat ink = cv::Mat::zeros(25, 27, CV_32F);
    const int ox = 8;
    const int oy = 7;
    for (int y = 0; y < templ.rows; ++y) {
        for (int x = 0; x < templ.cols; ++x) {
            ink.at<float>(oy + y, ox + x) = templ.at<float>(y, x);
        }
    }
    const cv::Mat line_mask = cv::Mat::zeros(25, 27, CV_8U);
    // 模板整体在 (ox,oy)，patch 起点故意偏 1px：±2px 对齐必须找到 1.0 的峰值。
    const double aligned = headscan::weighted_zncc_best(ink, templ, weight, line_mask,
                                                        cv::Rect(ox - 1, oy - 1, 11, 9), 0.25);
    CHECK(aligned == Catch::Approx(1.0).margin(1e-12));
    CHECK(headscan::weighted_zncc_best(ink, templ, weight, line_mask,
                                       cv::Rect(ox - 1, oy - 1, 11, 9), 0.25) == aligned);

    // 贴边 patch：越界 shift 被跳过，合法 shift 仍命中 1.0。
    cv::Mat edge_ink = cv::Mat::zeros(9, 11, CV_32F);
    templ.copyTo(edge_ink);
    CHECK(headscan::weighted_zncc_best(edge_ink, templ, weight, cv::Mat::zeros(9, 11, CV_8U),
                                       cv::Rect(0, 0, 11, 9),
                                       0.25) == Catch::Approx(1.0).margin(1e-12));
    // 所有 ±2px 窗口都越界 -> 0，不越界读取。
    CHECK(headscan::weighted_zncc_best(ink, templ, weight, line_mask, cv::Rect(-10, -10, 11, 9),
                                       0.25) == 0.0);
    CHECK(headscan::weighted_zncc_best(ink, templ, weight, line_mask, cv::Rect(25, 27, 11, 9),
                                       0.25) == 0.0);
}
