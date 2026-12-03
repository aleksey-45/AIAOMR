// 回归：符尾钩间白区判据必须按 deg 归一。P 归一化到 deg30 后 staff_gallery 的 2/3 钩符尾
// 退化成 1 钩（bar6/7/9 flags/hooks 少一半）。实测白区厚度/deg 稳定（~0.33–0.42deg，
// deg17 与 deg30 一致），而旧 white/dark 厚度比值闸的 dark 厚度是 2×distanceTransform 的
// 局部最大，低分辨率光栅化会把它放大，同一真符尾在 deg30 比值 1.55–1.61 反被 1.5 上限拒掉。
// 这里用两档尺度的真实测量值覆盖该判据。
#include "catch_amalgamated.hpp"

#include "../../staff/symbols/flag_scan.hpp"

namespace detail = aiaomr::measure::detail::staff;

TEST_CASE("flag bay: deg17 实测白区厚度通过", "[measure][staff][flag]") {
    CHECK(detail::flag_bay_thickness_accepted(6.4, 5.0, 17.0));
    CHECK(detail::flag_bay_thickness_accepted(7.2, 4.8, 17.0));
}

TEST_CASE("flag bay: deg30 实测白区厚度同样通过", "[measure][staff][flag]") {
    // 旧比值闸下 11.2/7.0≈1.60、10.0/6.7≈1.49..1.61 会被 1.5 上限拒掉。
    CHECK(detail::flag_bay_thickness_accepted(11.2, 7.0, 30.0));
    CHECK(detail::flag_bay_thickness_accepted(10.0, 6.7, 30.0));
}

TEST_CASE("flag bay: 过大/过小白区与不可测笔画被拒", "[measure][staff][flag]") {
    CHECK_FALSE(detail::flag_bay_thickness_accepted(30.0, 7.0, 30.0)); // 1.0deg 白区
    CHECK_FALSE(detail::flag_bay_thickness_accepted(2.0, 7.0, 30.0));  // 0.07deg 细缝
    CHECK_FALSE(detail::flag_bay_thickness_accepted(11.2, 0.5, 30.0)); // 笔画不可测
    CHECK_FALSE(detail::flag_bay_thickness_accepted(11.2, 7.0, 0.0));  // deg 非法
}