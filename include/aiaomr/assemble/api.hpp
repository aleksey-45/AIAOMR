#pragma once

// assemble 层公共 API：canonical 乐谱模型（ScoreDocument/LayoutResult）、装配入口与 JSON 导出。
//
// 把 skeleton/measure 的观测归一成展开后的物理小节/拍/音符；装配阶段产生的 warning 与
// 结构化 lossy 原因随 LayoutResult 返回。GP5 等目标格式由 writers 层消费这些值类型；
// 本层不依赖任何目标格式。
//
// 模型 JSON（schema_version=1）只用于只读消费者与 --dump 诊断，逐字节稳定；不进 GP5。

#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::assemble {

using common::Result;

// 时值：每全音符的等分数（乐理量，不是目标格式的编码值）。
enum class DurationValue : int {
    kWhole = 1,
    kHalf = 2,
    kQuarter = 4,
    kEighth = 8,
    kSixteenth = 16,
    kThirtySecond = 32,
    kSixtyFourth = 64,
};

// 滑音记号：语义枚举（记号本身，不携带任何目标格式的位值）；
// GP5 的 slide 位掩码由 writers/gp5 映射（见 encode.cpp 的 slide_mask）。
enum class SlideKind {
    kShiftSlideTo,
    kLegatoSlideTo,
    kOutDownwards,
    kOutUpwards,
    kIntoFromBelow,
    kIntoFromAbove,
};

// 音符类型：tie 表示"延续同弦前一个音"（GP5 只给延续音记 tie）。
enum class NoteKind {
    kNormal,
    kTie,
    kDead, // 闷音 X
};

// string 1 = 最低音弦（与 measure 层一致）；GP5 的 1 = 最高弦换算只在 GP5 writer 内部做一次。
struct Note {
    int string{0};
    int fret{0};
    NoteKind kind{NoteKind::kNormal};
    bool ghost{false};             // 括号/幽灵音：不重新弹，但不是延音
    std::vector<SlideKind> slides; // 同侧可多枚，GP5 用位掩码
};

// 一拍的性格：normal 有音符，rest 是明确休止，empty 是“没读出来”的占位。
// empty 不补音也不补休止：写出空 beat + 可选 text 标记，并在结果里计数，方便人工在 GP 里改。
enum class BeatKind {
    kNormal,
    kRest,
    kEmpty,
};

// 一拍。normal 必须带音符；rest/empty 必须不带音符。
struct Beat {
    DurationValue duration{DurationValue::kQuarter};
    bool dotted{false};
    BeatKind kind{BeatKind::kNormal};
    std::string text; // GP5 beat text；empty 时建议写原因（如 "UNREADABLE: glyph"）
    std::vector<Note> notes;
};

// 小节线样式：GP5 只有“单/双”两态（header flag 0x80）；final 按 double 写出并记 warning。
enum class BarlineStyle {
    kSingle,
    kDouble,
    kFinal,
};

// 连音语义：hammer-on（后音更高）、pull-off（后音更低）、generic slur（方向不定/未知）。
// 端点音高判不出或两端相等时保留 kSlur，不猜。
enum class SlurKind {
    kSlur,
    kHammerOn,
    kPullOff,
};

// 一段连音：from_beat/to_beat 是所在 Measure.beats 的下标（闭区间端点）；
// GP5 只表达 hammer/legato 位：对 [from_beat, to_beat) 的拍标位、终点拍不加。
struct SlurSpan {
    int from_beat{0};
    int to_beat{0};
    SlurKind kind{SlurKind::kSlur};
};

// 展开后的物理小节（多小节休止在装配阶段展开，本层不处理显示格）。
struct Measure {
    int index{0};        // 物理小节号 1..N
    int source_index{0}; // 来自哪个显示格（多小节展开时共享同一 source_index）
    int time_beats{4};
    int time_beat_type{4};
    int key_fifths{0}; // -7..7
    bool key_major{true};
    // 该显示格的有效谱号（ScoreMeta.clef/clef_changes 传播；多小节展开的物理小节同源）。
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    BarlineStyle barline{BarlineStyle::kSingle};
    bool repeat_open{false};
    int repeat_close{-1}; // -1 = 无；>=2 = 反复次数
    int repeat_alternative{0};
    std::vector<SlurSpan> slurs; // 本节拍下标上的连音段（起止闭区间端点）
    std::vector<Beat> beats;
};

// 曲谱头：skeleton 没有 title/artist/tuning/tempo，这些由 CLI/manifest 提供。
struct ScoreHeader {
    std::string title;
    std::string artist;
    std::string tabber;
    int string_count{0};     // 4..7：GP5 调弦只有 7 个槽位
    std::vector<int> tuning; // MIDI，低音弦在前；长度 = string_count
    int fret_count{24};
    int clef_transpose{-12}; // 贝斯谱默认 -12
    int tempo{120};
};

// 装配输入：skeleton/measure 不读的全局信息由 CLI/manifest 填。
struct WriterMetadata {
    std::string title;
    std::string artist;
    std::string tabber;
    std::vector<int> tuning; // 空=按 string_count 用标准贝斯调弦并记 warning
    int fret_count{24};
    int clef_transpose{-12};
    int tempo{0}; // 0=未提供；装配时按 120 写出并记 warning（不静默猜一个值）
};

// 数据保真损失的结构化记录：code 稳定可机器分类，message 给人看。
// GP5 子集表达不了的内容默认降级写出（不静默丢），由这里逐条标记。
struct LossyReason {
    std::string code;
    std::string message;
};

// 一个 TAB 列的对齐结果：只记录“归属到哪个 staff 事件/补写/丢弃”，不含时值推断。
struct AlignedColumn {
    double x{0.0};       // 页面 x（px）
    int event_index{-1}; // 命中的 staff 事件下标；-1 = 未命中
    int tick{0};         // 所在 beat 的起始 tick
    std::string status;  // matched | defaulted | dropped
};

// 单小节的对齐诊断。barlines/拍号未知时 bar_ticks 按 4/4 默认值算（lossy 另记）。
struct MeasureAlignment {
    int measure_index{0};
    int bar_ticks{0};
    int beats_ticks{0};            // 已产出 beat 的 tick 合计
    int events_without_columns{0}; // 有符头无数字：合法，只计数
    int columns_dropped{0};        // 落在休止上、未写出的数字（无符头列按 defaulted 补写）
    std::vector<AlignedColumn> columns;
};

struct ScoreDocument {
    ScoreHeader header;
    std::vector<Measure> measures;
    // 反复导航记号（segno/coda/fine/D.C./D.S./to-coda）：measure 沿用 skeleton 的显示格
    // index 语义（多小节展开不改写）；GP5 不写导航，由 GP5 writer 记 navigation_dropped。
    std::vector<skeleton::NavigationMark> navigations;
};

struct LayoutResult {
    ScoreDocument document;
    std::vector<std::string> warnings;
    // 非空 = 文档有损（GP5 子集外的结构被丢弃或按默认值补）。strict 写出时据此拒绝。
    std::vector<LossyReason> lossy_reasons;
    // 逐小节对齐诊断（--dump 时写 writers/alignment.json；不进 GP5）。
    std::vector<MeasureAlignment> alignment;
};

// 模型校验结果：errors 非空 = 文档不可写出；warnings 是人读降级记录，lossy_reasons 是
// 结构化保真损失（按 code 聚合、顺序固定）；incomplete_beats 是 kEmpty 占位拍数量。
struct ScoreValidation {
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    std::vector<LossyReason> lossy_reasons;
    int incomplete_beats{0};
};

// 校验 ScoreDocument 的结构/范围/时值合计/空拍/连音范围等模型不变量，只消费值对象；
// 输出顺序固定可复现（GP5 可表示范围由 writers/gp5 另行校验）。
ScoreValidation validate_score(const ScoreDocument& document);

// 中间导出：schema_version=1 的 score_doc.json（不含路径/时间，逐字节稳定）。
common::Json to_json(const ScoreDocument& document);

// 从 score_doc.json 读回；未知键忽略，缺字段/类型或未知枚举名返回 E_WRITE。
Result<ScoreDocument> from_json(const common::Json& json);

// 把全局信息、多小节展开、拍号/调号/反复/结尾映射成 ScoreDocument，并从 staff 符号
// （符头/符干/梁/符尾/休止/附点/连音）推导真实时值、把 TAB 列对齐成 Beat。
// 只有一侧有证据时也写音符：TAB 列没有符头→按默认四分音符补写；符头没有 TAB 列→用
// staff 音高（谱号+调号+临时记号）经调弦换算成弦/品。判不出音高/时值的拍保留 empty
// 占位；所有兜底逐条进 warnings + lossy_reasons（strict 写层据此拒绝）。
Result<LayoutResult> assemble_layout(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const WriterMetadata& metadata,
                                     const std::vector<measure::StaffSymbols>& staff_symbols = {});

// 写 <dir>/score_doc.json；options.json=false 时不写。
common::Result<void> dump(const ScoreDocument& document, const common::DumpOptions& options);

// 写 <dir>/alignment.json：逐小节 TAB 列 ↔ staff 事件的对齐诊断（只读产物，不进 GP5）。
common::Result<void> dump_alignment(const LayoutResult& layout, const common::DumpOptions& options);

} // namespace aiaomr::assemble
