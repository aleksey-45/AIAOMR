#pragma once

// writers 层公共 API（M4）：把 ScoreDocument 写成 Guitar Pro 5 文件。
//
// 本期只写 GP5 的一个子集：单轨、4..7 弦（GP5 调弦槽位上限 7）、whole..sixtyFourth
// 时值 + 附点、休止、弦号/品位、闷音、括号音、滑音、拍号/调号、反复。不写多轨/多声部/
// 和弦图/歌词/效果器/RSE 细节；GP5 表达不了的装配内容默认降级写出并标 lossy（结构化 code），
// strict 时由写层拒绝。只有一侧证据（TAB 或 staff）也写出音符：缺时值按默认四分音符并逐条
// 标 lossy；缺音高用 staff 谱面音高换算弦/品，只记 warning、不计 lossy。
//
// 实现是纯 C++（docs/spec/gp5_format_notes.md）；PyGuitarPro 只作为开发期 oracle
// 放在测试里，不进产品运行链。

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::writers {

using common::Result;

// 时值：值与 GP5 Duration 的代码一致（每全音符的等分数）。
enum class DurationValue : int {
    kWhole = 1,
    kHalf = 2,
    kQuarter = 4,
    kEighth = 8,
    kSixteenth = 16,
    kThirtySecond = 32,
    kSixtyFourth = 64,
};

// 滑音记号：值即 GP5 note effect 的 slide 位掩码。
enum class SlideKind : int {
    kShiftSlideTo = 0x01,
    kLegatoSlideTo = 0x02,
    kOutDownwards = 0x04,
    kOutUpwards = 0x08,
    kIntoFromBelow = 0x10,
    kIntoFromAbove = 0x20,
};

// 音符类型：tie 表示"延续同弦前一个音"（GP5 只给延续音记 tie）。
enum class NoteKind {
    kNormal,
    kTie,
    kDead, // 闷音 X
};

// string 1 = 最低音弦（与 measure 层一致）；GP5 的 1 = 最高弦换算只在本层内部做一次。
struct Note {
    int string{0};
    int fret{0};
    NoteKind kind{NoteKind::kNormal};
    bool ghost{false};             // 括号/幽灵音：不重新弹，但不是延音
    std::vector<SlideKind> slides; // 同侧可多枚，GP5 用位掩码
    bool slur{false};              // GP5 hammer/legato 位（H/P）；连续到下一个无该位的音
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

// 展开后的物理小节（多小节休止在装配阶段展开，本层不处理显示格）。
struct Measure {
    int index{0};        // 物理小节号 1..N
    int source_index{0}; // 来自哪个显示格（多小节展开时共享同一 source_index）
    int time_beats{4};
    int time_beat_type{4};
    int key_fifths{0}; // -7..7
    bool key_major{true};
    BarlineStyle barline{BarlineStyle::kSingle};
    bool repeat_open{false};
    int repeat_close{-1}; // -1 = 无；>=2 = 反复次数
    int repeat_alternative{0};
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
    double x{0.0};        // 页面 x（px）
    int event_index{-1};  // 命中的 staff 事件下标；-1 = 未命中
    int tick{0};          // 所在 beat 的起始 tick
    std::string status;   // matched | defaulted | dropped
};

// 单小节的对齐诊断。barlines/拍号未知时 bar_ticks 按 4/4 默认值算（lossy 另记）。
struct MeasureAlignment {
    int measure_index{0};
    int bar_ticks{0};
    int beats_ticks{0};          // 已产出 beat 的 tick 合计
    int events_without_columns{0}; // 有符头无数字：合法，只计数
    int columns_dropped{0};        // 落在休止上、未写出的数字（无符头列按 defaulted 补写）
    std::vector<AlignedColumn> columns;
};

struct ScoreDocument {
    ScoreHeader header;
    std::vector<Measure> measures;
};

struct LayoutResult {
    ScoreDocument document;
    std::vector<std::string> warnings;
    // 非空 = 文档有损（GP5 子集外的结构被丢弃或按默认值补）。strict 写出时据此拒绝。
    std::vector<LossyReason> lossy_reasons;
    // 逐小节对齐诊断（--dump 时写 writers/alignment.json；不进 GP5）。
    std::vector<MeasureAlignment> alignment;
};

// 写出选项。strict=true 时任何 lossy（空小节/未读出 beat/时值合计不符/装配降级）
// 都返回 E_WRITE 且不落盘；默认 false，写文件并在结果里标记 lossy。
struct WriteOptions {
    bool strict{false};
};

// 写出结果。roundtrip 不在这里：产品运行链没有 GP5 reader，roundtrip 是
// 测试/assessment 用开发期 oracle（PyGuitarPro）跑的验收门。
struct WriteResult {
    std::string output_path;
    std::uint64_t bytes{0};
    int measures{0};
    int incomplete_beats{0}; // kEmpty 的数量；>0 表示文件可打开但需要人工改
    std::vector<std::string> warnings;
    // 非空 = 写出的文件与输入文档不是等价保真（子集降级/空小节/未读出 beat/时值不符）。
    std::vector<LossyReason> lossy_reasons;
    bool lossy{false};
};

// 写一个已装配完成的 .gp5（ScoreDocument 契约）：只做写层校验（空小节/时值合计/kEmpty
// 等）与编码，不含装配阶段的 lossy/strict；产品路径请用 write_score。保留旧签名给
// write 子命令与编码器测试直接驱动。先写 <path>.tmp 再原子改名；失败不留下半成品。
// 结构/范围/编码不合法时返回 E_WRITE，不做任何截断或替换；kEmpty beat 写出空拍 +
// 可选 text 标记并计入 incomplete_beats（不猜音符/休止）。
// 空小节/时值合计不符等“可写出但不完整”的情况默认降级写出并标 lossy；strict 时 E_WRITE。
Result<WriteResult> write_gp5(const ScoreDocument& document,
                              const std::filesystem::path& output_path,
                              const WriteOptions& options = {});

// 统一写出入口的产物：装配结果（--dump 用）与合并两侧 lossy/warnings 后的写出摘要。
struct ScoreWriteResult {
    LayoutResult layout;
    WriteResult write;
};

// 统一写出入口（产品路径）：assemble_layout -> 合并装配 lossy/warnings（排在前）-> write_gp5。
// 直接 API 与 CLI 共用这一份合并/strict 逻辑；strict 时任一侧有损都返回 E_WRITE 且不落盘。
// staff_symbols 可省略或传空向量：没有 staff 节奏证据时按 TAB 列/默认四分兜底并逐条记 lossy，
// 不越界、不猜休止。
Result<ScoreWriteResult> write_score(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const WriterMetadata& metadata,
                                     const std::filesystem::path& output_path,
                                     const WriteOptions& options = {},
                                     const std::vector<measure::StaffSymbols>& staff_symbols = {});

// 已装配 LayoutResult 的直接写出：复用同一合并/strict 逻辑，返回含两侧合并结果的 WriteResult。
Result<WriteResult> write_score(const LayoutResult& layout,
                                const std::filesystem::path& output_path,
                                const WriteOptions& options = {});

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

} // namespace aiaomr::writers
