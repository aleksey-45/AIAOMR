#pragma once

// measure_split 单测入口声明：split 的 staff/TAB 分带、右缘补线与尾格证据 helper。
// 实现与 find_measure_boxes 同在 measure_split.cpp；本头只声明 skeleton 单测直接调用的入口，
// 不放 inline 实现、不跨层暴露，公共 API 不变。
// 坐标均为 purified page 坐标；各阶段与拆分前 find_measure_boxes 的对应代码逐段等价。

#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "internal/barline_evidence.hpp"
#include "internal/image.hpp"
#include "internal/system_detect.hpp"

namespace aiaomr::skeleton::detail {

// staff 带竖线 run：多 staff 行时用整组系统带；贯穿带断线时退回“每行同一 x 都有竖线”的交集。
// T18：thin 宽度门统一为 2px（只丢 1px 细线）；原“右缘补线候选”（被 3px 门删掉的 ≥2px run）已删。
std::vector<Run> split_staff_band_runs(const Gray& gray, const SystemCore& system, int x0, int x1,
                                       double cut, const SkeletonThresholds& thresholds);

struct TabBandRuns {
    std::vector<Run> runs;
    bool trusted{false};
};

// TAB 带竖线 run；不完整 TAB 带（拼接缝把 4 弦切成 2–3 弦）太窄，按 TAB 带判小节线不可靠，
// 这类系统回退五线带。完整 4 弦带的实际高度约 3*1.5deg。
TabBandRuns split_tab_band_runs(const Gray& gray, const SystemCore& system, int x0, int x1,
                                double cut, const SkeletonThresholds& thresholds);

// 右缘终止小节线可能只画在某一带（视频里 TAB 带或五线带都出现过缺失）。
// 所选带没到达右缘时，从另一带补一条贴右缘的竖线，避免把最后一个真小节并进前一格。
// right_edge 是“右缘”基准：调用方取该系统自身竖线证据的右端（两带 run 的 max(last)），
// 不再用整页内容框右端（页面右留白/噪声白边不会把真右小节线挤出 edge_take 窗口）。候选 run
// 必须落在 [right_edge-edge_take, right_edge+edge_take] 内：只接受贴着系统右端的线。
void split_extend_runs_to_right_edge(std::vector<Run>& runs, const std::vector<Run>& other,
                                     int right_edge, double deg,
                                     const SkeletonThresholds& thresholds);

// --- 尾格伪格证据（实现在 measure_split.cpp；tail_box_evidence_test 直接调用） ---

// 尾格内部（去掉谱线/TAB 弦线行与左右边界列）是否有内容墨迹。
bool tail_box_has_content_ink(const Gray& gray, const common::Rect& box,
                              const std::vector<float>& line_ys, double cut, int edge_px);
// 一段竖直 run（[x_begin,x_end] 列）是否贯穿整页内容高度：整页边框线从内容顶附近一直到
// 内容底附近，竖向覆盖率 >=85%；普通小节线只覆盖谱带，顶/底会留出大片空白。
bool column_run_spans_content(const Gray& gray, int x_begin, int x_end, const common::Rect& content,
                              double cut, int edge_px);

} // namespace aiaomr::skeleton::detail
