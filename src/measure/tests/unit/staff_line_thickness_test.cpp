// M6：谱线擦除参数由实测线厚推导（staff spacing 归一）的单元测试。
// measure 测试 target 不带 opencv include，这里只声明公开的纯计算接口并链接 measure lib。
#include <catch_amalgamated.hpp>

namespace aiaomr::measure::detail::staff {

struct StaffLineThickness {
    double px{0.0};
    double deg{0.0};
    int samples{0};
};

struct StaffLineMaskParams {
    double tol_px{1.0};
    int max_thickness{3};
};

StaffLineMaskParams staff_line_mask_params(const StaffLineThickness& thickness);

}  // namespace aiaomr::measure::detail::staff

namespace staff = aiaomr::measure::detail::staff;

TEST_CASE("staff line thickness: 实测厚度 -> 擦除参数（P/V 同一公式）",
          "[measure][staff][thickness]") {
    // 测不到：回退旧默认 1px / 3px。
    {
        const auto params = staff::staff_line_mask_params(staff::StaffLineThickness{});
        CHECK(params.tol_px == 1.0);
        CHECK(params.max_thickness == 3);
    }
    // 细线（清晰扫描 ~1px）：与旧默认等价，P 行为不变。
    {
        staff::StaffLineThickness thickness;
        thickness.px = 1.0;
        thickness.deg = 0.059;
        const auto params = staff::staff_line_mask_params(thickness);
        CHECK(params.tol_px == 1.0);
        CHECK(params.max_thickness == 3);
    }
    // 厚线（视频/拼接 ~3px，deg≈0.15）：tol 随厚度增大、上限随厚度放宽。
    {
        staff::StaffLineThickness thickness;
        thickness.px = 3.0;
        thickness.deg = 0.15;
        const auto params = staff::staff_line_mask_params(thickness);
        CHECK(params.tol_px == 1.5);
        CHECK(params.max_thickness == 5);
    }
    // 更厚（4px）：tol=2、max=6。
    {
        staff::StaffLineThickness thickness;
        thickness.px = 4.0;
        const auto params = staff::staff_line_mask_params(thickness);
        CHECK(params.tol_px == 2.0);
        CHECK(params.max_thickness == 6);
    }
    // 极端厚（10px）：上限收回，避免把符干整段擦掉。
    {
        staff::StaffLineThickness thickness;
        thickness.px = 10.0;
        const auto params = staff::staff_line_mask_params(thickness);
        CHECK(params.tol_px == 4.0);
        CHECK(params.max_thickness == 12);
    }
}
