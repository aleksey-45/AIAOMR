#pragma once

// system/detect/internal：系统带检测拆分后的线块/带构造类型与各 TU 函数。detect.cpp 只保留
// detect_system_bands / detect_system_bands_by_spacing 两个公共入口的编排；线行投影、
// V 拼接（页高比例 gap）路径、按线距结构判定的布局路径分在 detect/ 下的多个 TU 里。
// 内部头，只在 src/purify/ 内使用，不属于 public API。

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "../../internal/image_ops.hpp"
#include "../../internal/system_band.hpp"
#include "../detect.hpp"

namespace aiaomr::purify::detail {

// V 拼接路径沿用的固定灰度阈值：抽取前就是这个值，改它会改变 V 拼接结果。
inline constexpr double kDarkThreshold = 170.0;

// V 拼接路径的线块：按 gap 聚中心，块内 < 2 行的残线丢弃。
struct Block {
    int begin{0};
    int end{0};
    int lines{0};
    std::size_t first_center{0}; // 块首线在 centers 中的下标；块内线连续
};

enum class BlockKind { kStaff, kTab, kOther };

// 结构判定路径的线块：自带线中心（合并缺弦块时会拼进邻块的线），并记录类型。
struct TypedBlock {
    std::vector<int> centers;
    BlockKind kind{BlockKind::kOther};

    int begin() const {
        return centers.front();
    }
    int end() const {
        return centers.back();
    }
    int lines() const {
        return static_cast<int>(centers.size());
    }
};

struct BandMargins {
    int top{0};
    int bottom{0};
};

struct BandGaps {
    int block{0};
    int pair{0};
};

// ---- 线行投影（line_scan.cpp）----

// 把页面按行投影成“线行”，再把相邻线行聚成每根线的中心 y（自上而下）。
// 线行/中心都为空表示这一页没有可用的乐谱线。dark_cut 由调用方给：
// V 拼接用固定阈值（行为不变），布局用自适应阈值（净化页线可能偏浅）。
std::vector<int> detect_line_centers(const GrayImage& gray, const SystemDetectParams& params,
                                     double dark_cut);

// 残区短系统的线行检测：线行阈值不再固定占全页宽，而是 max(min_fraction*宽,
// relative_fraction*本区最长线行)。视频末行只有半页宽（甚至更窄），固定 0.6 会把整行丢掉；
// 相对阈值让短行的谱线重新成为线行，同时仍排除同区里更短的横梁行。
std::vector<int> detect_line_centers_relative(const GrayImage& gray, double dark_cut,
                                              double min_fraction, double relative_fraction,
                                              int cluster_gap);

// 布局路径的自适应灰度阈值：净化页的谱线可能被缩放成浅灰（170–200），固定 170 会漏线。
// 按像素直方图 p80 − offset 取阈值，与 skeleton 的 adaptive_cut 同口径。
double adaptive_layout_cut(const GrayImage& gray, const SystemDetectParams& params);

// ---- V 拼接（页高比例 gap）路径（band_gap.cpp）----

// 统计带上下白边里的墨迹：同一系统在两帧里可能一个完整、一个被截断，
// 完整版本的墨迹更多，拼接时优先选完整版本（完整覆盖截断）。
void accumulate_band_ink(SystemBand& band, const GrayImage& gray);

std::vector<Block> group_line_blocks(std::span<const int> centers, int block_gap);

// V 拼接路径的带：第一块 + 可选第二块，历史字段语义（staff_lines/tab_lines）。
// 第一块必定来自“首个未消费线块”；second 为空表示这条带只有一个线块。
std::optional<SystemBand> make_band(const GrayImage& gray, std::span<const int> centers,
                                    const Block& first, const Block* second,
                                    const BandMargins& margins, const SystemDetectParams& params);

// V 拼接路径：系统 = 五线块 + TAB 块（两块相邻、间隙在页高比例阈值内）。
std::vector<SystemBand> build_bands_by_gap(const GrayImage& gray, std::span<const int> centers,
                                           std::span<const Block> blocks, int pair_gap,
                                           const BandMargins& margins,
                                           const SystemDetectParams& params);

// 过滤顶部/底部被 UI 或残线切出来的“半系统”。布局识别（P2）要保留这类短带并按
// clipped_* 标记，所以把过滤做成可选（params.drop_half_bands）。
void drop_half_bands(std::vector<SystemBand>& bands, const SystemDetectParams& params);

BandMargins proportional_margins(int page_height, const SystemDetectParams& params,
                                 int spacing);
BandGaps proportional_gaps(int page_height, const SystemDetectParams& params, int spacing);

// ---- 按线距结构判定的布局路径（band_spacing.cpp）----

// 估 staff 线距 s：对相邻中心差做直方图，取“计数足够的最小差值”作为基准，
// 再取 [base, ratio×base] 内全部 gap 的中位数，吸收 13/14 交替的真实线距。
int estimate_line_spacing(std::span<const int> centers, const SystemDetectParams& params);

// 块的“类型”由自身等距程度判断：staff 线距≈s，TAB 弦距≈1.5s。
BlockKind classify_block(double median_gap, int spacing, const SystemDetectParams& params);

// 结构判定路径的线块：保留 1 行块（缺弦 TAB 会被切成“2 行 + 1 行”），后面再拼回去。
std::vector<TypedBlock> raw_typed_blocks(std::span<const int> centers, int block_gap, int spacing,
                                         const SystemDetectParams& params);

// 缺弦切开的单线块并回相邻 tab 块；相邻 tab 块间距 ≤ tab_merge×s 时合并成一块。
std::vector<TypedBlock> build_typed_blocks(std::span<const int> centers, int spacing,
                                           const SystemDetectParams& params);

// 结构判定路径的带：N 个 staff 块（自上而下）+ 可选 1 个最下方的 tab 块；TAB-only 带
// 只有 tab 块。块类型写入 SystemBand::blocks，first/second 仍按旧语义填首个 staff/TAB。
std::optional<SystemBand> make_typed_band(const GrayImage& gray,
                                          std::span<const TypedBlock*> staff_blocks,
                                          const TypedBlock* tab, const BandMargins& margins,
                                          const SystemDetectParams& params, int spacing);

} // namespace aiaomr::purify::detail
