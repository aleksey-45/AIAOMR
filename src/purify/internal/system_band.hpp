#pragma once

// purify/internal/system_band：系统带值类型（页面坐标）。
// stitch 用带级 NCC 拼接，system 检测器直接产出这个类型；把它放在 internal/ 让两侧都只依赖
// 值类型本身，避免 system 检测头反向 include stitch 头形成层内 include 环。

#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::purify::detail {

// 格式常量（非校准阈值）：staff 固定 5 线、TAB 固定 4 弦；最小可识别线数/缺失带上限
// 由格式容限派生，不再作为独立可调阈值登记。
inline constexpr int kStaffLineCount = 5;
inline constexpr int kCompleteTabStrings = 4;
inline constexpr int kMinStaffLines = kStaffLineCount - 2;                     // 至少 3 线
inline constexpr int kMinTabLines = kCompleteTabStrings - 1;                   // 至少 3 弦
inline constexpr int kMaxMissingStaffLines = kStaffLineCount - kMinStaffLines; // 最多缺 2 线
// 单个 staff 块的行数上限：5 线（裁剪/混线容差到 6）。>6 行只可能是 staff+TAB/多块被块距
// 粘连（既有页首 staff→TAB 仅 ~1.78s < block_gap 2.2s 时会并成 9 行块），不能当单 staff 并入
// N-staff 系统，沿用旧行为单独成带。
inline constexpr int kMaxSingleStaffBlockLines = kStaffLineCount + 1;

// 帧边切残方向：完整副本可能在相邻帧，只有这类带允许按“前缀/后缀”匹配。
enum class ClipEdge { kNone, kTop, kBottom };

// 布局路径的单个线块：类型 + 块内线中心 y（自上而下）。类型来自线距判定
// （staff 线距≈1.0s、TAB 弦距≈1.5s），供 layout 推断行结构与后续块类型证据使用。
struct SystemBandBlock {
    common::RowKind kind{common::RowKind::kStaff};
    std::vector<int> centers;
};

struct SystemBand {
    int y0{0};      // 页面坐标，含上方印刷号/符干白边
    int y1{0};      // 页面坐标，含 TAB 下方白边
    int core_y0{0}; // 系统线块核心（仅五线+TAB），用于相邻帧 NCC 匹配
    int core_y1{0};
    int staff_lines{0}; // 首个 staff 块的行数（正常 5）
    int tab_lines{0};   // TAB 块的行数（正常 4–6）；0 表示没检测到第二块
    // 两个线块内部各线行的中心 y（自上而下）。布局配对按声明取用，避免二次扫描；
    // 第二块不存在时 second_line_centers 为空。V 拼接/旧调用方沿用 first/second 两槽；
    // 布局路径的 N-staff 结构见 blocks：first_line_centers == blocks 首个 staff 块，
    // second_line_centers == TAB 块（无 TAB 为空）。
    std::vector<int> first_line_centers;
    std::vector<int> second_line_centers;
    // 块类型证据：布局路径为 TAB 之前连续 staff 块（N≥1）+ 可选 1 个最下方的 TAB 块，
    // TAB-only 带只有 1 个 kTab 块；V 页高比例路径沿用两槽，记首块 staff + 次块 TAB。
    std::vector<SystemBandBlock> blocks;
    int first_line{0};  // 带内第一根线（五线的最上线）的行号；被帧顶切时用来跳过残缺的行
    long top_ink{0};    // 带上方白边里的墨迹量（超高音符/符梁；截断帧会偏少）
    long bottom_ink{0}; // 带下方白边里的墨迹量
    ClipEdge clip_edge{ClipEdge::kNone}; // 带被帧顶/帧底切残（缺 staff 线或 TAB 块）
};

} // namespace aiaomr::purify::detail
