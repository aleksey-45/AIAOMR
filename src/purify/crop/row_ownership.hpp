#pragma once

// T14 per-row ink ownership + shared-structure cut（purify 内部；不改公共层）。
// 契约见 docs/archive/reports/20261223_t14e_ownership_result.md：
//  - 只对 multi-staff system（>=2 个 staff 行，含 kDrop 参与）计算；
//  - 非结构 ink = 二值墨迹 − staff/TAB 线 − 共享小节线；8-连通分量按 staff 锚定规则
//    归 row / shared / decoration，装饰不进任何行；
//  - 共享小节线单列（x 为 measure grid；run 记录覆盖行），按行复制 y 切片；
//  - 行裁片 = 本行 owned 分量 + shared 分量 + 本行 staff/TAB 线 + 共享小节线切片，
//    他行墨迹/装饰置白；crop.lines 相对 crop.image；rows[].lines 仍为净化页坐标。
// 旧 1 staff(+TAB) system 不进入本模块（RowLine.crop 保持 nullopt，行为不变）。
// 契约：multi-staff 下每个 kept staff/TAB 行有 crop；kNumber（mark_rows，无线位/无音乐 ink）
// 与 kDrop 行无 crop —— kNumber 不是音乐行，调用方必须把它排除在 all_cropped/行切分之外。
// 已知限制（D4）：band 外的分量只收「与 band 内 ink 相交/连通」的加线音符；完全落在 band 外且
// 与 band 无连通的加线音符（如无符干全音符）仍按装饰处理、不进任何行裁片。

#include <optional>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"

namespace aiaomr::purify::detail {

struct RowCutResult {
    // 与 system.rows 对齐（含 kDrop）：multi-staff 时每个 kept 行给 crop；kDrop 行也为
    // 参与归属但与 kept 行同算，输出时由 cut 丢弃。legacy 时为空。
    std::vector<std::optional<RowCrop>> crops;
    std::vector<int> shared_barlines; // 净化页坐标 x，升序；不含最左 system 起始/brace
    int unresolved_components{0};     // 归属未决、按 shared 兜底的分量数（诊断/测试）
};

// 对一条 multi-staff system 做 ownership/cut。dark_cut 为页面灰度墨迹阈值（Otsu，1..255）。
// 返回 false 表示该 system 不适用（<2 个 staff 行、band 为空或页图无效）。
bool compute_row_cut(const common::Image& image, const GrayImage& gray, float dark_cut,
                     const ScoreSystem& system, RowCutResult& out);

} // namespace aiaomr::purify::detail
