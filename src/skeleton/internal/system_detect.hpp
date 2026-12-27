#pragma once

// skeleton 内部系统/小节框检测：purify systems 消费后的 SystemCore、V 行兜底检测、
// 系统内小节切分，以及 crop 与 header 切分共用的边界装饰裁切辅助。
// 输入是 image.hpp 的灰度页与 skeleton public 阈值类型；不依赖结构记号/印刷号/header。
// 坐标均为 purified page 坐标；不跨层暴露。

#include <optional>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "image.hpp"

namespace aiaomr::skeleton::detail {

// 五线组与 TAB 组配对后的系统核心；白边/裁片在 api 层加。
struct SystemCore {
    int page{0};
    int top{0};
    int bottom{0};
    float deg{0.0f};
    std::vector<float> staff_lines;
    std::vector<float> tab_lines;
    std::vector<SystemRow> rows; // 垂直结构，自上而下；staff 可多行
};

// --- crop/header 切分辅助（crop/crop.cpp 与 api/header_cut.cpp 共用） ---

// thresholds 默认值 = 默认配置；生产路径由 api.cpp 从 SkeletonOptions 传入。
// 小节裁片左右边界装饰（小节线/反复圆点）宽度：从 edge_x 向 direction(+1=向右/-1=向左) 搜索
// max_trim_deg 内的墨迹；只有"装饰墨迹 + 明显空白间隔"才返回需裁掉的像素数（含 2px 线宽余量），
// 否则返回 0（内容紧贴边界，宁可不裁也不切内容）。
// crop/crop.cpp：小节裁片框（横向裁边界装饰、纵向外扩）与 header 裁除。
int safe_header_cut(const Gray& gray, int x, int x_min, int y0, int y1, double cut,
                    const std::vector<float>& line_ys, int max_back_px);
// TAB 谱号 "TAB"（竖排三字母）检测：返回 tab 行应左裁到的页面 x（0=未检出；用于系统首格裁片）。
int tab_clef_cut_x(const Gray& gray, double cut, const common::Rect& box,
                   const std::vector<float>& tab_lines);
common::Rect expand_box_to_ink(const Gray& gray, const common::Rect& box, double max_extend_deg,
                               float deg, int page_height, double cut, int y_min, int y_max);
// 谱线外加线锚定：找最外侧 ledger line，把裁片扩到加线外 1deg；是 expand_box_to_ink 的补充。
common::Rect expand_box_to_ledger(const Gray& gray, const common::Rect& box,
                                  const SystemCore& system, double cut, int y_min, int y_max);
common::Rect expand_box_vertical(const common::Rect& box, double margin_deg, float deg,
                                 int page_height);
bool clip_header(std::vector<common::Rect>& boxes, int header_right);
int decoration_trim_px(const Gray& gray, double cut, const SystemCore& system, int edge_x,
                       int direction, double max_trim_deg);

// 小节切分：只返回系统内的切分边界（不含 header 裁除/crop，那在 api 层做）。
std::vector<common::Rect> find_measure_boxes(const Gray& gray, const SystemCore& system,
                                             const common::Rect& content, double cut,
                                             std::vector<SkeletonWarning>& warnings,
                                             const SkeletonThresholds& thresholds = {},
                                             const std::vector<int>* shared_barlines = nullptr);
// 同一算法的可写入口：闭运算就地改系统带 ROI 像素，返回前恢复，避免每系统复制整页灰度。
// 生产路径（ensure_plan_boxes）用它；const 入口仅作单测/只读兼容封装。
std::vector<common::Rect>
find_measure_boxes_inplace(Gray& gray, const SystemCore& system, const common::Rect& content,
                           double cut, std::vector<SkeletonWarning>& warnings,
                           const SkeletonThresholds& thresholds = {},
                           const std::vector<int>* shared_barlines = nullptr);

// 行模式合并行兜底（recover.cpp）：在 [gap_top,gap_bottom) 的横线 run 里找一条完整系统行
// （staff 5 连 + TAB 4–6 连）。允许线组窗口里混入 1–2 条杂线：页缝处残留的视频 UI 横条
// 会插进等距线组，把连续窗口版的 5 连窗口全部破坏、整条系统漏掉。
// 成功返回页面坐标的 SystemCore（rows=staff+tab），否则 nullopt。
std::optional<SystemCore> detect_spurious_tolerant_row(const Gray& gray,
                                                       const std::vector<LineRun>& runs,
                                                       int page_index, int gap_top, int gap_bottom,
                                                       double cut,
                                                       const SkeletonThresholds& thresholds);

} // namespace aiaomr::skeleton::detail
