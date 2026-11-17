#pragma once

// measure 层节奏几何接口（M3c）：只从五线谱带读节奏，不读五线谱音高、不接 TAB。
// M3d 用这些事件与 TAB 数字块按 x 对齐，再装配 Beat/Note；本文件不进 include/aiaomr，
// 公共契约仍是 read_measure（M3d 才把它接到 read_measure 里）。
//
// 判据全部以 deg（谱线间距）为单位，不写死像素；视频尺度只做明显兜底、不承诺。
// 判不准返回 RhythmStatus::kAbstain + reason；三连音/多声部/倚音等明确不支持的记谱
// 返回 kUnsupported + reason，不硬读成普通时值（不补音、不猜时值）。

#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure {

// 一个节奏事件 = 一个 onset；同 x 的和弦（共享符干的多符头）合成一个事件。
// duration_ticks 已含附点倍率；rest=true 时 head_box 是休止字形外接框。
// flags 是符尾/横梁层数：0=四分（有符干）、1=八分、2=十六分、3=三十二分；
// 空心符头由 half/whole 两个布尔位区分（不在 flags 里编码）。
struct RhythmEvent {
    int x_center{0};        // 裁片像素：符头中心（和弦取中位）/ 休止字形中心
    int onset_tick{0};      // 从 0 起，按 x 升序累加前面事件时值
    int duration_ticks{0};  // 实际时值（附点已 ×1.5）；0=判不出（该事件不可用）
    int flags{0};           // 符尾/横梁层数 0..3
    bool beamed{false};     // flags>0 且来自横梁（而不是符尾钩）
    bool rest{false};
    bool dotted{false};
    bool tie_in{false};     // 与前一个同高事件有连音弧
    bool tie_out{false};    // 与后一个同高事件有连音弧
    bool head_clipped{false};   // 符头被裁片切掉，位置由符干/横梁恢复
    double confidence{0.0}; // 0..1；由符头/符干/符尾/附点各分相乘或取最小
    common::Rect head_box;                  // 主符头（或休止字形）外接框
    std::vector<common::Rect> head_boxes;   // 和弦的全部符头框（含 head_box）
    common::Rect stem_box;                  // 符干（可空）
    common::Rect flag_box;                  // 符尾钩/横梁外接框（可空）
    common::Rect dot_box;                   // 附点（可空）
};

// 结果状态：kOk 的 events 可用；kAbstain/kUnsupported 时 events 为空，reason 是原因码。
enum class RhythmStatus {
    kOk = 0,
    kAbstain,
    kUnsupported,
};

struct RhythmReport {
    RhythmStatus status{RhythmStatus::kOk};
    std::string reason;          // 非 kOk 时的原因码（见 docs/plan 与报告）
    int bar_ticks{0};            // 本小节应有 tick（beats_per_measure × ticks_per_beat）
    int duration_ticks_sum{0};   // 事件时值合计（M3d 用它做 bar 自洽校验）
    std::vector<RhythmEvent> events;
    std::vector<Evidence> evidence;   // 原始几何证据（供 dump/review 复核）
};

// 读一个小节的节奏几何：输入是小节裁片图 + 相对裁片的五线 y（5 条）+ deg + 上下文。
// 输入非法（空图/deg<=0/线数不是 5/上下文非法）返回 E_MEASURE_FAILED；
// 判不准/不支持返回 report.status，不抛异常。同输入重复运行事件逐字段一致。
Result<RhythmReport> detect_rhythm(const common::Image& image,
                                   const std::vector<float>& staff_lines, float deg,
                                   const MeasureContext& context, const ReadOptions& options);

// 序列化：单事件/整报告；供 M3d/dump/诊断测试共用，字段稳定可 diff。
common::Json to_json(const RhythmEvent& event);
common::Json to_json(const RhythmReport& report);

}  // namespace aiaomr::measure
