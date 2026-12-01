#pragma once

// meta 子模块内部共享（非 public）：header 字形候选、拍号字形读取 helper。
// 由 meta.cpp（系统 header）、meta_shared.cpp（字形候选/起点）、timesig.cpp（拍号事件）共用。

#include <optional>
#include <utility>
#include <vector>

#include "aiaomr/skeleton/api.hpp"

#include "../internal/image.hpp"
#include "../system/marks_common.hpp"

namespace aiaomr::skeleton::detail {

int header_window_px(const Gray& gray, int x_left, double deg,
                     const SkeletonThresholds& thresholds);

// 谱带内每一列（去掉谱线行后）的墨迹列段；header 字形按列段切分。
struct HeaderItem {
    ColumnRun run;
    int abs_x0{0};
    int abs_x1{0};
    bool split{false};   // 谱表中线上方、下方都有墨 → 拍号候选特征
};

int staff_left_edge(const Gray& gray, double cut, const std::vector<float>& staff_lines,
                    int min_run_px);
int fallback_header_right(const Gray& gray, double cut, int x_left, double staff_top,
                          double staff_bottom, double deg,
                          const std::vector<float>& staff_lines,
                          const SkeletonThresholds& thresholds, bool loose_start,
                          double band_pad_deg, double window_deg);
std::vector<HeaderItem> header_items(const InkBand& band, int staff_middle_y, double deg);
std::optional<GlyphCanvas> digit_canvas(const InkBand& band, int x0, int x1, int y0, int y1);

bool is_timesig_geometry(const HeaderItem& item, double deg,
                         const SkeletonThresholds& thresholds, bool allow_wide = false);

// 拍号字形：上下两半分别读数字（支持多位数）；两边都过阈值且分母合理才算读到。
struct TimesigGlyph {
    bool digits_ok{false};
    int beats{0};
    int beat_type{0};
    double confidence{0.0};
};
TimesigGlyph read_timesig_glyph(const InkBand& band, const HeaderItem& item,
                                int staff_middle_y, double deg,
                                const SkeletonThresholds& thresholds);

// --- 签名字形几何 helper（signature_helpers.cpp） ---
common::Rect item_page_box(const InkBand& band, const HeaderItem& item);

struct ClefDotScan {
    int count{0};
    int right{0};   // 最右圆点的页面 x；0=没有
};
ClefDotScan scan_clef_dots(const Gray& gray, double cut, int clef_right, double staff_top,
                           double staff_bottom, const std::vector<float>& lines, double deg,
                           const SkeletonThresholds& thresholds);

// 粘连成一段宽字形的调号簇：按连通域/竖笔拆出，只给裁切与复核，fifths=0 表示不硬猜。
std::optional<SignatureGlyph> key_cluster_glyph(const InkBand& band, const HeaderItem& item,
                                                const std::vector<float>& lines, double deg,
                                                const SkeletonThresholds& thresholds,
                                                int row_index);
std::optional<SignatureGlyph> stroke_key_cluster(const InkBand& band, const HeaderItem& item,
                                                 double deg,
                                                 const SkeletonThresholds& thresholds,
                                                 int row_index);

// V 视频帧拍号数字读不出时的结构兜底：两个上下叠、中心 x 重合的数字块（或合并成一的高块）。
std::optional<SignatureGlyph> time_signature_from_components(
    const InkBand& band, const HeaderItem& item, int staff_middle_y, double deg, int row_index);

// 临时升降号 vs 调号：临时号右侧 4deg 内有同一线/间（中心 y 几乎相等）的符头。
bool accidental_has_following_notehead(const Gray& gray, double cut, const HeaderItem& item,
                                       const std::vector<float>& lines, double deg);

}  // namespace aiaomr::skeleton::detail
