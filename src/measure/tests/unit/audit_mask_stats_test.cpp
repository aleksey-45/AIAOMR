#include "catch_amalgamated.hpp"

#include "opencv2/core.hpp"

#include "../../audit/internal.hpp"

namespace detail = aiaomr::measure::detail;

TEST_CASE("measure audit: mask 覆盖率分母是内容墨迹，不是行区带面积", "[measure][audit]") {
    cv::Mat ink = cv::Mat::zeros(10, 10, CV_8U);
    ink(cv::Rect(1, 1, 2, 2)).setTo(255);                 // 4 个墨迹像素
    cv::Mat valid_region(10, 10, CV_8U, cv::Scalar(255)); // 行区带 100 像素（含纸白）

    detail::AuditMasks masks;
    masks.hard_structure = cv::Mat::zeros(10, 10, CV_8U);
    masks.soft_structure = cv::Mat::zeros(10, 10, CV_8U);
    masks.symbol_shape = cv::Mat::zeros(10, 10, CV_8U);
    masks.symbol_shape(cv::Rect(1, 1, 2, 2)).setTo(255); // 覆盖全部墨迹
    masks.ui = cv::Mat::zeros(10, 10, CV_8U);
    masks.header = cv::Mat::zeros(10, 10, CV_8U);

    const detail::MaskStats stats = detail::compute_mask_stats(ink, valid_region, masks);

    // 符号 mask 覆盖 100% 的墨迹；按行区带面积算只会得到 4/100。
    CHECK(stats.symbol_ratio == Catch::Approx(1.0));
    CHECK(stats.hard_ratio == Catch::Approx(0.0));
    CHECK(stats.header_ratio == Catch::Approx(0.0));
}