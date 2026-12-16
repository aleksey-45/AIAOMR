#pragma once

// skeleton 小节线/反复圆点共享证据（B2）：split 切分与 marks 结构记号共用竖线扫描、
// 细线过滤、聚簇与圆点连通域；差异只以显式参数表达。坐标均为 purified page 坐标；不跨层暴露。

#include <cmath>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "image.hpp"

namespace aiaomr::skeleton::detail {

// 一条竖线 run：横向 [first,last] 列（含端点）；split 的列 run 与 marks 的 stroke 共用。
struct Run {
    int first{0}, last{0};
    int width() const {
        return last - first + 1;
    }
};

// 间距 <= gap 合并的线簇（反复记号的多根竖线组）。
struct Cluster {
    std::vector<Run> runs;
    int first() const {
        return runs.front().first;
    }
    int last() const {
        return runs.back().last;
    }
    int center() const {
        return static_cast<int>(std::lround((first() + last()) / 2.0));
    }
    double center_x() const {
        return static_cast<double>(first() + last()) / 2.0;
    }
};

// 竖线扫描参数；split 与 marks 的既有差异由字段显式承载，算法不复制：
// - 行带/覆盖阈值/比较符：split 严格 >，marks >=；
// - core_ratio：split 单 staff 要求深墨比例，其余 0（关闭）；
// - column_gap：split 只合并相邻列（1），marks 按 bar_column_merge_deg 圆整；
// - thin_filter_min_width：split 存在宽线时滤掉细线，marks 不滤（0）。
struct BarScanSpec {
    int x0{0}, x1{0}, y0{0}, y1{0};
    double cut{0.0}, coverage{0.0};
    bool coverage_inclusive{false};
    double core_ratio{0.0};
    int column_gap{1}, thin_filter_min_width{0};
};

// [x0,x1)x[y0,y1) 内逐列统计暗像素，间距 <= column_gap 的合格列合成 run，
// 再按需执行“存在宽 run 时只保留宽 run”的细线过滤。
std::vector<Run> scan_bar_runs(const Gray& gray, const BarScanSpec& spec);

// 按 run 间距 <= gap 聚簇；gap 由调用方按各自 deg 阈值给出（split 圆整、marks 不圆整）。
std::vector<Cluster> cluster_bar_runs(const std::vector<Run>& runs, double gap);

// 圆点行口径：split 用圆整带顶的相对坐标（行=1.5/2.5deg），marks 用未圆整 staff_top
// 的页面绝对坐标。
enum class RepeatDotRowFrame { kRelativeToBand, kPageStaffTop };

// 反复圆点证据：五线带内对 [x0,x1) 做一次 8 邻域连通域扫描，数 1.5/2.5deg 行容差内的圆点
// （尺寸/面积门取自 thresholds.common）；x 窗由调用方按既有 reach 口径给出。
int count_repeat_dots(const Gray& gray, double cut, double staff_top, double staff_bottom,
                      RepeatDotRowFrame row_frame, int x0, int x1, double deg,
                      const SkeletonThresholds& thresholds);

} // namespace aiaomr::skeleton::detail
