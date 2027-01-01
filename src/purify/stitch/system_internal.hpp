#pragma once

// stitch/system_internal：stitch/system 拆分后的各 TU（拼接主流程 system.cpp、带输出、
// 帧序去重、页切分、接缝检测/裁边/去重）共用的内部类型与函数。只在 src/purify/ 内使用，
// 不属于 public API。

#include <algorithm>
#include <cmath>
#include <optional>
#include <span>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../internal/image_ops.hpp"
#include "system.hpp"

namespace aiaomr::purify::detail {

// 行去重共享判据（行模式 row_model 与 system seam 去重共用）：内容/号行 NCC 门槛。
// 两侧帧边裁切/号行不可用的更严差值仍由各自模块保留，不在这里合并。
inline constexpr double kRowDupContentNcc = 0.90;
inline constexpr double kRowDupNumberNcc = 0.82;

// 相邻系统带之间插入的空白：按带高比例，不再用固定 px。
inline int band_gap_px(int band_height) {
    return std::max(4, static_cast<int>(std::lround(band_height * 0.04)));
}

// 系统行的完整度：staff 五线 + TAB 弦数按饱和值计分（旧路径去重与行模式代表行取舍共用）。
inline int row_band_completeness(const SystemBand& band) {
    return std::min(band.staff_lines, 5) + std::min(band.tab_lines, 4);
}

// 带内容完整度：线数之外再看小节线覆盖/页边裁切。仅用 band + 全宽灰度样本计算，
// 扫描一次；用于替换“带上下白边墨迹量”这个会把相邻系统/UI 噪声当完整的弱判据。
struct BandCompleteness {
    int line_score{0};        // row_band_completeness
    int barline_count{0};     // 五线块内检测到的竖线数（≈小节数 + 1）
    int complete_measures{0}; // 相邻小节线之间确有内容的区间数
    int first_bar_x{0};
    int last_bar_x{0};
    bool edge_clipped{false}; // 帧边/左右边裁切；同内容优先不裁的一版
    long margin_ink{0};       // 仅用于诊断输出，不参与取舍
};

// sample_top：样本首行在帧内的 y（FrameBands.sample_offsets）；合并行样本传 0 且 band 用 meta。
BandCompleteness band_completeness(const SystemBand& band, const GrayImage& sample, int sample_top);

// candidate 是否严格优于 kept；完全相等返回 false（保持先出现/原顺序）。
bool band_more_complete(const BandCompleteness& candidate, const BandCompleteness& kept);

// 系统带输出时上下留白：页高比例给主值，下限按 staff 线距；无 spacing 时退回旧下限。
inline double band_line_spacing(const SystemBand& band) {
    const std::vector<int>& lines =
        band.first_line_centers.size() >= 2 ? band.first_line_centers : band.second_line_centers;
    if (lines.size() < 2) {
        return 0.0;
    }
    std::vector<int> gaps;
    gaps.reserve(lines.size() - 1);
    for (std::size_t i = 1; i < lines.size(); ++i) {
        gaps.push_back(lines[i] - lines[i - 1]);
    }
    std::sort(gaps.begin(), gaps.end());
    return static_cast<double>(gaps[gaps.size() / 2]);
}
inline int band_extra_top(int source_height, double spacing = 0.0) {
    const int floor_px = spacing > 0.0 ? static_cast<int>(std::lround(spacing * 2.0)) : 24;
    return std::max(floor_px, static_cast<int>(std::lround(source_height * 0.06)));
}
inline int band_extra_bottom(int source_height, double spacing = 0.0) {
    const int floor_px = spacing > 0.0 ? static_cast<int>(std::lround(spacing * 1.0)) : 18;
    return std::max(floor_px, static_cast<int>(std::lround(source_height * 0.05)));
}

// 行匹配逐行统计（行内容 NCC / 号行 NCC 共用）：只依赖 (line_source, value) 与公共列窗
// (edge_cols, cols)；同一带在 build/dedupe 的多次配对里复用，不重复分配 4 条数组。
struct RowStats {
    std::vector<int> sum;
    std::vector<int> sq;
    std::vector<uint8_t> line;
    std::vector<int> dark;
    int edge_cols{-1};
    int cols{-1};
};

// 行匹配输入：一个带的 160 列原始样本（线行判定/号行 NCC）、160 列平滑样本（内容 NCC
// 取值），以及样本坐标里的五线首线行（band.first_line - sample_top）。纯值数据，缓存见
// FrameBandsCache。
struct BandRowSample {
    GrayImage raw;
    GrayImage smooth;
    int first_line{0};
};

// 一帧的系统带 + 每个带的灰度缩略（相邻帧 NCC 匹配用）。
struct FrameBands {
    std::vector<SystemBand> bands;
    std::vector<GrayImage> samples;  // 每个 band 的灰度缩略（匹配用）
    std::vector<int> sample_offsets; // 样本首行在帧内的 y；band.first_line 不是样本坐标
    bool ok{false};
};

// system 路径的显式匹配缓存（OrderedStitchContext 持有）：按 [frame][band] 惰性缓存带
// 完整度、160 列行样本与逐行统计，build/dedupe 共用；FrameBands/BandRowSample 保持纯值
// 数据，拷贝不再携带缓存；行模式（RowAssembler）不建此缓存。
struct FrameBandsCache {
    struct Band {
        std::optional<BandCompleteness> completeness;
        std::optional<BandRowSample> row_sample;
        // 内容 NCC 用 (raw 线行, smooth 取值)；号行 NCC 用 (raw, raw)。按 (edge_cols, cols)
        // 缓存，键不同（不同采样宽度/边裁）才重算。
        std::optional<RowStats> content_stats;
        std::optional<RowStats> number_stats;
    };
    std::vector<std::vector<Band>> bands;

    // 取/建 [frame][band] 槽位：按当前帧带数惰性扩展。
    Band& slot(const FrameBands& frame, std::size_t frame_index, std::size_t band) {
        if (bands.size() <= frame_index) {
            bands.resize(frame_index + 1);
        }
        std::vector<Band>& slots = bands[frame_index];
        if (slots.size() < frame.bands.size()) {
            slots.resize(frame.bands.size());
        }
        return slots[band];
    }
};

// 按 (frame, band) 取/建 band 完整度缓存：build/dedupe 共用，同一带只扫描一次。
const BandCompleteness& band_completeness_cached(const FrameBands& frame, std::size_t band,
                                                 FrameBandsCache& cache, std::size_t frame_index);

// 检测一帧的系统带并裁出匹配缩略；不足 2 个可用带时 ok=false。
FrameBands extract_bands(const common::Image& image);

// 行模式（row_mode）用：按线距结构判定 staff/TAB 线块再配对成带，而不是按页高比例 gap。
// V 截图帧顶常切在 TAB 区域，比例 gap 会把“上一行残 TAB + 下一行 staff”错配成一条带；
// 结构判定按块内线距区分 staff≈1.0s / TAB≈1.5s，只把 staff 块与紧随其后的 TAB 块配对，
// 孤立 TAB 块单独成带（也就是被帧顶切剩的下半行）。至少 1 个带即 ok=true。
// declared_staff_rows > 0：纯 staff 页（无 TAB）每 system 的 staff 行数（如钢琴 2），
// 用于按声明把线块分组成 system band；0=未声明（旧行为）。
FrameBands extract_bands_structured(const common::Image& image, int declared_staff_rows = 0);

// ---- 行模式与旧路径重复行去重共用的行级判据 ----

// 带顶贴帧边（≤ 该行数）视为号行被切：按带高比例，不再用固定 px。
inline int row_top_glue_px(int band_height) {
    return std::max(3, static_cast<int>(std::lround(band_height * 0.02)));
}

// 匹配缩略图只压缩列、保留原始行数：谱线/音符是细横线，按宽高等比缩到 160 宽会让行数
// 掉到 20 多行，横线占满画面，不同小节行也会虚高。
GrayImage column_sample(const GrayImage& gray, int max_cols);

// 行内容 NCC：从五线第一根线（first_line）往下对齐，按 24 行一段算 NCC 后取中位数
// （视频截图有进度条/高亮污染，少数段被污染时中位数仍稳定；剔掉“整行都是谱线”的行）。
double row_content_ncc(const GrayImage& upper_sample, const SystemBand& upper_band,
                       const GrayImage& lower_sample, const SystemBand& lower_band);

// 行 NCC 的公共窗口实现：在 a/b 的 [start, start+rows) × [0, columns) 内跳过线行后算一次 NCC。
// 供 row_content_ncc 分段调用和 line_block_ncc 单窗口调用共用，阈值/跳过线行口径只维护一处。
struct RowNccWindow {
    double ncc{-1.0};
    std::size_t samples{0};
};
RowNccWindow row_ncc_window(const GrayImage& a, const GrayImage& b, int start_a, int start_b,
                            int rows, int columns);
// 同上，但只比较 [column_offset, column_offset+columns) 列；行比较用它避开页边 UI 列。
RowNccWindow row_ncc_window_with_offset(const GrayImage& a, const GrayImage& b, int start_a,
                                        int start_b, int rows, int columns, int column_offset);

// 印刷号行的 NCC：同一行的号相同、不同行的号不同，用来排除“重复段落音乐几乎相同、
// 只有号不同”的误判。号行被帧顶/页顶切掉的一侧由调用方通过 has_number_row 标记（切了传
// false），任一侧不可用返回 -2。
double row_number_ncc(const GrayImage& upper_sample, const SystemBand& upper_band,
                      bool upper_has_number_row, const GrayImage& lower_sample,
                      const SystemBand& lower_band, bool lower_has_number_row);

// 同一行的行结构是否一致：staff 线数相等、TAB 弦数差 ≤1、五线线距接近、band 高接近。
bool row_structure_compatible(const SystemBand& a, const SystemBand& b);

// 两行是否同一系统行：结构一致 + 行内容 NCC + 印刷号行 NCC（号行不可用只用内容）。
// 相邻帧重叠检测与全序列去重共用，避免整带灰度 NCC 被谱线/横梁抬成假重复。
// 直接消费 FrameBands 的带样本，不复制 band。
struct RowMatch {
    bool structure{false};
    // 帧边残带缺一根 staff 线时走的宽松匹配；只有 clipped 侧带 clip_edge 时置位。
    bool staff_line_gap{false};
    double content{-1.0};
    double number{-2.0};
    bool matched{false};
};
// allow_staff_line_gap：只给全序列去重用；相邻帧重叠检测保持严格，避免改帧拼接。
RowMatch match_row_bands(const FrameBands& upper, std::size_t upper_band, const FrameBands& lower,
                         std::size_t lower_band, bool allow_staff_line_gap = false);
// system 路径带显式匹配缓存（同一带的 160 列样本与逐行统计只算一次）；frame 下标对应 cache。
RowMatch match_row_bands_cached(const FrameBands& upper, std::size_t upper_band,
                                const FrameBands& lower, std::size_t lower_band,
                                bool allow_staff_line_gap, FrameBandsCache& cache,
                                std::size_t upper_frame, std::size_t lower_frame);

// 取相邻帧的重叠系统带数：后帧前 k 个系统带与前帧最后 k 个一一对应。
int overlap_band_count(const FrameBands& upper, const FrameBands& lower);
int overlap_band_count_cached(const FrameBands& upper, const FrameBands& lower,
                              FrameBandsCache& cache, std::size_t upper_frame,
                              std::size_t lower_frame);

// 按系统带裁出整页宽的 RGB 图；带外未覆盖区域补白。
common::Image crop_band_image(const common::Image& image, const SystemBand& band, int page_width);

// 按系统带裁出整页宽的掩码；尺寸不匹配时返回空白掩码。
Mask crop_band_mask(const Mask& mask, const SystemBand& band, int page_width);

// [y0, y1) 行区间里的谱线中心：暗像素占宽 >= 35% 的行先按连续段成线，线内小断口容差
// 由观测到的典型线行厚度导出。P2.5 跨帧合并用线网格对齐；不做灰度相关，只依赖行投影。
std::vector<int> line_centers(const GrayImage& gray, int y0, int y1);

// [y0, y1) 行区间里的竖线（小节线）x：列内暗像素（<170）占该区间行数 >= 85% 的列按连续
// 列聚成线（宽度 >6px 的粗块不算小节线），取连续段中点。行模式的竖线序列/对齐与系统带
// 完整度（小节线数/左右端覆盖）共用同一证据；y0/y1 由调用方按各自窗口显式给出。
std::vector<int> barline_centers(const GrayImage& gray, int y0, int y1);

// 从 [lo, hi) 行区间向上找内容块起点：hi 为内容块底部（不含），遇到连续 blank_run 行
// 无墨迹即停。返回内容块首行；没有内容时返回 hi。
int find_content_top(const GrayImage& gray, int lo, int hi);

// 行内“线行”计数（暗像素占宽比例 >= 0.35）；用于合并带上部缺失带的 staff 线数校验。
int count_line_rows(const GrayImage& gray, int y0, int y1);

// 旧顺序拼接（P2.5 跨帧半系统合并、相邻带去重）主流程；row mode 检测不到完整行时回退到它。
StitchOutput stitch_systems_ordered(std::span<const common::Image> images,
                                    std::span<const Mask> masks, const PurifyOptions& options,
                                    int* row_count = nullptr);

} // namespace aiaomr::purify::detail
