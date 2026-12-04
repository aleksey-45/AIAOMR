#pragma once

// skeleton 系统行检测内部共享（非 public）：五线组/TAB 组/layout 行匹配的中间结构与跨 TU 判据。
// 实现按职责拆成多个 TU：
//   staff.cpp  横线 run 等距判据与五线组定位（uniform_spacing 供 TAB/layout 复用）；
//   tab.cpp    TAB 线组定位、灰度重扫补线、不完整组兜底；
//   layout.cpp 已知垂直结构（layout 行序列）在 runs 上的匹配；
//   lines.cpp  find_systems 入口与 SystemCore 组装。
// 不跨层暴露；只允许 src/skeleton/system/lines* 使用。

#include <cstddef>
#include <optional>
#include <vector>

#include "../../internal/image.hpp"
#include "../../internal/system_detect.hpp"

namespace aiaomr::skeleton::detail::lines {

// 五线组：runs 中 [start, start+staff_lines) 的等距行。
struct StaffGroup {
    std::size_t start{0};
    int top{0};
    int bottom{0};
    double spacing{0.0};
};

// TAB 线组：保存实际 y（可能是 runs 里的线，也可能是重扫灰度补回来的浅色线）。
struct TabGroup {
    std::vector<int> rows; // TAB 弦线 y（页面坐标，升序）
    double spacing{0.0};
    std::size_t end_index{0}; // runs 中第一根 > 最后一根 TAB 线的下标（继续扫描用）
    int count() const {
        return static_cast<int>(rows.size());
    }
    int top() const {
        return rows.front();
    }
    int bottom() const {
        return rows.back();
    }
};

// 已知垂直结构（如 staff+staff）的匹配结果：rows 为页面坐标的行，end 为最后一行之后的下标。
struct RowMatch {
    std::vector<SystemRow> rows;
    std::size_t end{0};
    double spacing{0.0};
};

// 在 runs[start, start+count) 里判等距并返回间距中位数；越界/间距非正/不等距返回 nullopt。
std::optional<double> uniform_spacing(const std::vector<LineRun>& runs, std::size_t start,
                                      int count, double tol);

// TAB 弦距是否合理：真实 ≈1.5×staff 线距（配置下限 ratio≈1.2s），上限放到 2.4s。
// 只卡下限时，跨系统的 4 根等距线（实测 5.1s）会被当成一根 TAB，把下一条系统并进上一行。
bool plausible_tab_spacing(double spacing, double min_spacing);

// 从 runs[start] 起找 staff_lines 条等距横线；找不到返回 nullopt。
std::optional<StaffGroup> find_staff(const std::vector<LineRun>& runs, std::size_t start,
                                     const SkeletonThresholds& thresholds);

// 在五线下沿之后找 TAB 组：完整组优先，失败重扫灰度补线，仍失败退回不完整（2–3 弦）。
// partial=true 表示返回的是不完整组；补线成功时向 warnings 追加 tab_lines_recovered。
std::optional<TabGroup> find_tab_after(const Gray& gray, double cut,
                                       const std::vector<LineRun>& runs, std::size_t staff_start,
                                       const StaffGroup& staff, bool& partial,
                                       std::vector<SkeletonWarning>& warnings,
                                       const SkeletonThresholds& thresholds);

// 按 layout 行序列在 runs 里匹配一组行；number 行无横线不支持。
bool match_layout_rows(const std::vector<LineRun>& runs, std::size_t start,
                       const std::vector<RowKind>& layout, const SkeletonThresholds& thresholds,
                       RowMatch* match);

} // namespace aiaomr::skeleton::detail::lines
