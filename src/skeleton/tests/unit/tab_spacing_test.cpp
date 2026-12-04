// TAB 弦距合理性：真实弦距 ≈1.5×staff 线距，配置下限 1.2s。只卡下限时，跨系统的 4 根
// 等距线（da_shi 实测 5.1s）会被当成一根 TAB，把下一条系统整条并进上一行。
#include "catch_amalgamated.hpp"

#include "../../system/lines/internal.hpp"

using aiaomr::skeleton::detail::lines::plausible_tab_spacing;

TEST_CASE("tab spacing: 1.5s 合理，跨系统的 5.1s 被拒", "[skeleton][lines]") {
    const double staff_spacing = 21.0;
    const double min_spacing = 1.2 * staff_spacing; // 配置 tab_spacing_ratio 下限

    CHECK(plausible_tab_spacing(1.5 * staff_spacing, min_spacing));
    CHECK(plausible_tab_spacing(1.2 * staff_spacing + 1.0, min_spacing));
    CHECK_FALSE(plausible_tab_spacing(1.2 * staff_spacing, min_spacing));
    CHECK_FALSE(plausible_tab_spacing(2.5 * staff_spacing, min_spacing));
    CHECK_FALSE(plausible_tab_spacing(5.1 * staff_spacing, min_spacing));
}