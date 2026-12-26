#pragma once

// meta 子模块：从一条窄墨迹带读取上下叠放的拍号数字（分子/分母）。
// 一个职责：把“竖直叠放数字”的行/列墨迹投影、半区数字 canvas 读取与候选分割行的等价类
// 枚举封装为 BandInkProfile + read_timesig_glyph / read_stacked_timesig；页面、header 与事件
// 逻辑不在此模块内（InkBand、HeaderItem、deg、thresholds 由调用方传入）。
// 供 timesig_events.cpp（拍号事件/系统内变更）与 header/signature 的拍号读取共用。

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "../system/common.hpp"
#include "meta_internal.hpp"

namespace aiaomr::skeleton::detail {

// 拍号字形：上下两半分别读数字（支持多位数）；两边都过阈值且分母合理才算读到。
struct TimesigGlyph {
    bool digits_ok{false};
    int beats{0};
    int beat_type{0};
    double confidence{0.0};
};

// 一条墨迹带在给定列区间内的行/列墨迹投影：构造一次后可多次查询（半区几何、列 run、墨迹
// 包围盒、整行是否有墨），避免每试一个候选分割行都重扫整条带。每列一个行位图（64 行/字）。
class BandInkProfile {
  public:
    BandInkProfile(const InkBand& band, int x0, int x1, int y0, int y1);

    struct BBox {
        int left{0};
        int right{-1};
        int top{0};
        int bottom{-1};
        bool valid() const {
            return right >= left && bottom >= top;
        }
    };
    // 列区间 [x_begin, x_end]（含端点）× 行区间 [row_begin, row_end) 的墨迹紧包围盒。
    std::optional<BBox> ink_bbox(int x_begin, int x_end, int row_begin, int row_end) const;
    // 行区间 [row_begin, row_end) 内按“该列是否有墨”切出的连续列段（列间隙不合并）。
    std::vector<std::pair<int, int>> column_runs(int x_begin, int x_end, int row_begin,
                                                 int row_end) const;
    // 该行在投影列区间内是否有墨。
    bool row_has_ink(int row) const;
    // 该列在行区间 [row_begin, row_end) 内的墨迹像素数。
    int ink_count_in_rows(int x, int row_begin, int row_end) const;

  private:
    static const int kWordBits = 64;
    int x0_{0};
    int x1_{-1};
    int y0_{0};
    int rows_{0};
    int words_{0};
    std::vector<std::uint64_t> columns_;  // [x - x0_] * words_ + word
    std::vector<std::uint64_t> row_mask_; // words_：任一列在该行有墨
    bool column_has_ink_in_rows(int x, int row_begin, int row_end) const;
};

// 拍号字形：上下两半分别读数字（支持多位数）；两边都过阈值且分母合理才算读到。
// split_abs_y >= 0 时按该页面 y 位置分割（系统内变更检测）；否则按 staff_middle_y 行中线。
TimesigGlyph read_timesig_glyph(const InkBand& band, const HeaderItem& item, int staff_middle_y,
                                double deg, const SkeletonThresholds& thresholds,
                                int split_abs_y = -1);

// 在 item.run 的 [top+1, bottom] 内枚举上下分割行并读拍号（band 局部坐标），返回置信度最高
// 且过 change_digit_accept 的合格字形；没有时返回 nullopt。评估顺序同逐行枚举（升序、严格 >
// 取首个），仅跳过与上一分割墨集完全相同的“空行分割”等价类（见 stacked_digits.cpp）。
std::optional<TimesigGlyph> read_stacked_timesig(const InkBand& band, const HeaderItem& item,
                                                 double deg, const SkeletonThresholds& thresholds);

} // namespace aiaomr::skeleton::detail
