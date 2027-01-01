#pragma once

// stitch/system/internal：旧顺序拼接（P/S 扫描与已按捕获顺序的 V 截图）的内部数据结构与
// 各阶段函数。system.cpp 只做入口编排；带输出、帧序去重、页切分、P2.5 跨帧合并分在
// system/ 下的多个 TU 里。内部头，只在 src/purify/ 内使用，不属于 public API。

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "../overlap.hpp"
#include "../system_internal.hpp"

namespace aiaomr::purify::detail {

// ---- P2.5 跨帧“半系统”合并证据 ----
// 一次跨帧合并在输出序列里需要记住的证据：上帧缺失带行区间 + 下帧跳过的半截号行。
struct FrameMerge {
    bool candidate{false}; // 满足“贴边半系统”候选条件，尝试过合并
    bool merged{false};    // 合并成功
    int prefix_frame{-1};
    int prefix_y0{0};
    int prefix_y1{0};
    int skip{0};            // 下帧首带从该行开始取（跳过被切/偏亮的半截号行）
    int lower_y1{0};        // 下帧首带输出下边界（行区间 [skip, lower_y1)）
    int clamp_upper_y1{-1}; // 上帧末带输出下边界（避免把下条系统的号行算进上一条带）
    double confidence{0.0};
    int overlap_rows{0};
    int line_residual{0};  // 共同线号偏移的最大残差（px）
    double deg{0.0};       // 线距（px）
    double pixel_ncc{0.0}; // 对齐点灰度 NCC（辅助证据，不参与对齐）
    std::string reason;    // candidate && !merged 时的原因
};

// 规划一次跨帧合并；只在 detect_systems 且相邻帧系统带完全无重叠时调用。
// candidate=false 表示帧缝不像切在同一系统中间；candidate && !merged 时 reason 说明原因。
FrameMerge plan_frame_merge(std::span<const common::Image> images,
                            const std::vector<FrameBands>& frames, std::size_t upper_index,
                            std::size_t lower_index);

// ---- 输出序列中的一条系统带 ----
// 一条待输出系统带在输出序列中的描述。
struct BandRef {
    std::size_t frame{0};
    std::size_t band{0};
    // 页分组：该行第一次进入输出序列时所属的输入帧。内容版本可能被后续帧更完整的副本替换，
    // 但页归属必须留在首次出现的位置，否则 preserve_input_pages 下按内容帧切页会把行挪到
    // 后面的页里、破坏谱面顺序。
    std::size_t page_group{0};
    // 该带贴帧顶被切（y0==0）时，小节号行在上一帧里还完整：把上一帧的号行贴回上方。
    int prepend_frame{-1};
    int prepend_y0{0};
    int prepend_y1{0};
    // P2.5 跨帧合并：把 prefix 帧 [prefix_y0, prefix_y1) 的像素补在本带上方，
    // 本帧从 skip 行开始取（跳过被切/偏亮的半截号行）。
    int merge_frame{-1};
    int merge_prefix_y0{0};
    int merge_prefix_y1{0};
    int merge_skip{0};
    double merge_confidence{0.0};
    std::vector<MergePart> merged_from;
    // 输出带下边界上限（-1=不夹）：上帧末带不能把下条系统的号行一起带走。
    int clamp_y1{-1};

    bool merging() const {
        return merge_frame >= 0;
    }
};

// 顺序拼接的共享上下文：输入、每帧系统带、输出页与告警。page/out 在阶段间原地演进，
// 保证告警与页顺序都和原单函数实现一致。
struct OrderedStitchContext {
    std::span<const common::Image> images;
    std::span<const Mask> masks;
    const PurifyOptions& options;
    std::vector<FrameBands> frames;
    // 帧匹配的显式缓存（带完整度/行样本/逐行统计），按 [frame][band] 惰性填充。
    FrameBandsCache band_cache;
    int page_width{0};
    int max_stitch_height{0};
    StitchOutput out;
    StitchedPage page;
};

// 当前页有内容时落到 out.pages，并重置 page；页宽/通道用 page_width 恢复。
void flush_stitch_page(OrderedStitchContext& ctx);

// 一条系统带在源帧里的裁剪行区间：内容（五线最上线 .. TAB 末弦）+ 规则留白（上方跟着墨迹
// 走到五线外的最高记号），并与同帧相邻系统在中点处分界；带外残谱/播放器灰带不进入输出。
// 无有效裁剪时返回 false。
bool resolve_band_crop(const BandRef& ref, const FrameBands& frame, const common::Image& source,
                       SystemBand* crop_band);

// 页内相邻系统带之间插入的空白（行）：把裁剪掉的留白挪到带间，保持页内系统节距。
// 切页估算与贴图必须用同一个值，否则打包页会超出 max_stitch_height。
int page_band_gap(const OrderedStitchContext& ctx, const BandRef& ref, int band_height);

// 输出一条系统带（含上下留白、号行补回、P2.5 跨帧合并）；裁剪高度无效时跳过。
void append_band(OrderedStitchContext& ctx, const BandRef& ref, const FrameBands& frame,
                 bool allow_page_break);

// 把各帧系统带排成输出序列：相邻帧重叠带版本替换、P2.5 跨帧合并尝试与告警。
std::vector<BandRef> build_band_sequence(OrderedStitchContext& ctx);

// 同一条系统在上下两帧的 y 偏移（upper_row = lower_row + shift）。
// 两帧各自检出的五线可能只是 5 根里的一部分且缺的不是同一根，所以不能按数组下标对减：
// 用线差做候选、灰度 NCC 消歧。返回 nullopt=对不上（调用方退回独立带/旧窗口）。
std::optional<int> align_band_shift(const common::Image& upper_image,
                                    const common::Image& lower_image, const SystemBand& upper_band,
                                    const SystemBand& lower_band);

// 序列级行内容去重：保留更完整的版本，丢弃重复带并产告警。
std::vector<BandRef> dedupe_band_sequence(OrderedStitchContext& ctx,
                                          const std::vector<BandRef>& sequence);

// cut-plan 页切分 + 按页渲染；cut plan 无效时回退逐带增量打包。
void render_ordered_pages(OrderedStitchContext& ctx, const std::vector<BandRef>& deduped_sequence);

} // namespace aiaomr::purify::detail
