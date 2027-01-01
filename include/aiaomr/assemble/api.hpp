#pragma once

// assemble 层公共 API：canonical 乐谱模型（ScoreDocument/LayoutResult）、装配入口与 JSON 导出。
//
// 把 skeleton/measure 的观测归一成展开后的物理小节/拍/音符；装配阶段产生的 warning 与
// 结构化 lossy 原因随 LayoutResult 返回。目标格式（GP7 / MusicXML）由 writers 层消费这些值类型；
// 本层不依赖任何目标格式。
//
// 模型 JSON（schema_version=2，canonical track 容器）只用于只读消费者与 --dump 诊断，逐字节稳定；
// 不写进目标文件。from_json 兼容旧单轨 schema_version=1（或缺失）并迁移成 target-only 容器。

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/pitch.hpp"
#include "aiaomr/common/row_spec.hpp"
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
// 各目标格式如何表达/降级由 writers 层决定。
enum class SlideKind {
    kShiftSlideTo,
    kLegatoSlideTo,
    kOutDownwards,
    kOutUpwards,
    kIntoFromBelow,
    kIntoFromAbove,
};

// 音符类型：tie 表示"延续前一个音"（延续音，不单独发音；起点由 writer 标出）。
enum class NoteKind {
    kNormal,
    kTie,
    kDead, // 闷音 X
};

// string 1 = 最低音弦（与 measure 层一致）；目标格式的弦位换算由 writer 负责。
struct Note {
    int string{0};
    int fret{0};
    NoteKind kind{NoteKind::kNormal};
    bool ghost{false};             // 括号/幽灵音：不重新弹，但不是延音
    std::vector<SlideKind> slides; // 同侧可多枚；目标文件由 writer 决定表达/降级
    // canonical track 字段（JSON v2）：string/fret 作为旧 writer/测试的 TAB 兼容镜像保留；
    // canonical Note 以 written_pitch 为写谱音高、tab 为可选 TAB 位置；非 TAB 轨 tab 为空。
    int staff{0};                               // 轨道内 staff 下标（0 起）
    std::optional<common::Pitch> written_pitch; // 写谱音高；canonical 轨必填
    std::optional<common::TabPosition> tab;     // TAB 位置；有 TAB 网格的轨必填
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
    std::string text; // 拍文本标记（GP7 FreeText / MusicXML words）；empty 时建议写原因（如
                      // "UNREADABLE: glyph"）
    std::vector<Note> notes;
    int voice{0}; // 同一 staff 的并行声部下标（0=主声部）
};

// 小节线样式：单/双/终三态；目标格式无独立 final 类型时按 double 写出并记 warning。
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

// 一段连音：from_beat/to_beat 是所在 Measure.beats 的下标（闭区间端点，两端都包含）。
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
    int string_count{0};     // 4..7：TAB 调弦只有 7 个槽位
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
// 目标格式表达不了的内容默认降级写出（不静默丢），由这里逐条标记。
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

// 写谱调号（canonical per-staff/per-measure）；fifths -7..7，major 当前恒 true（已知限制）。
struct KeySignature {
    int fifths{0};
    bool major{true};

    bool operator==(const KeySignature&) const = default;
};

// 调号变化：measure 为显示格 index（与 skeleton meta/T03/T23 对齐）；fifths 空 = unknown
// （≠ 0）。major 当前生产端恒 true。
struct KeyChange {
    int measure{0};
    std::optional<int> fifths;
    bool major{true};
};

// 一个 staff 的写谱谱号/调号初始值与变化（measure=显示格 index，升序）。clef 用 skeleton
// 的枚举（treble 由 T20 增加）；key 为空 = unknown；changes 的 measure 从 1 起。
struct Staff {
    int index{0}; // 轨道内 0 起，自上而下；跨 system 稳定
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<skeleton::ClefChange> clef_changes;
    std::vector<KeyChange> key_changes;
};

// 单个 staff 在一个物理小节内的内容；clef/key 是该小节生效的写谱值（由 Staff 初始+变化
// 按 source_index 传播，validate 校验一致）。
struct StaffMeasure {
    skeleton::Clef clef{skeleton::Clef::kUnknown};
    std::optional<KeySignature> key;
    std::vector<Beat> beats;
    std::vector<SlurSpan> slurs;
};

// 一个 track 在一个全局物理小节内的内容。dense 对齐全局 measures（measure_index = 1..N）；
// present=false = 该轨在这一小节缺席（不伪装成休止/空拍，不能有 staves/beats）；
// present=true 且 beats 为空 = 该轨存在但未读出（旧 empty_measure lossy 口径）。
struct TrackMeasure {
    int measure_index{0};
    bool present{true};
    std::vector<StaffMeasure> staves; // present 时长度 = Track.staves.size()
};

// 轨道头：身份用 TrackId（不按 instrument）；transpose_semitones 是乐器移调
// （sounding = written + transpose）；clef_transpose 只是谱面/谱号显示参数。
// 有 TAB 网格的轨（目标 bass/TAB 等）string_count/tuning/fret_count 有效；staff-only 轨
// string_count=0、tuning 空、tab 空，由 T19D 做虚拟网格投影。program 空 = 由 writer 按乐器
// 默认（不静默当 0）。
struct TrackHeader {
    common::TrackId id;
    std::string name;
    common::Instrument instrument{common::Instrument::kUnknown};
    int transpose_semitones{0};
    int string_count{0};
    std::vector<int> tuning; // MIDI，低音弦在前；长度 = string_count（string_count>0 时）
    int fret_count{24};
    int clef_transpose{0}; // 显示/谱号八度参数，不是乐器移调；目标 bass 为 -12
    std::optional<int> program;
};

struct Track {
    TrackHeader header;
    std::vector<Staff> staves;
    std::vector<TrackMeasure> measures; // dense，与 ScoreDocument.measures 等长对齐
};

// 目标引用：目标轨 + 目标 staff（显式 @track 可能让目标轨含多行 staff；目标行不一定 staff 0）。
struct TargetRef {
    common::TrackId track;
    int staff{0};
};

struct ScoreDocument {
    // 曲级共享结构 + 旧目标投影：header（shared 字段 + 目标 TAB 兼容字段）、measures（共享
    // 物理小节序列 + 目标 staff 旧投影字段）、navigations。T18B 起由同一份 canonical 数据
    // 生成；T19 切换前旧 writer 继续只读这里。
    ScoreHeader header;
    std::vector<Measure> measures;
    // 反复导航记号（segno/coda/fine/D.C./D.S./to-coda）：measure 沿用 skeleton 的显示格
    // index 语义（多小节展开不改写）；GP7 writer 记 navigation_dropped，MusicXML 写出。
    std::vector<skeleton::NavigationMark> navigations;
    // system 断行（布局）：升序的显示小节号，表示在该小节之后换行；不含末 system；
    // 空 = 无显式断行。多小节休止展开后指向显示格最后一个物理小节；多轨共享。
    std::vector<int> system_break_after;
    // canonical track 容器（T18A）：tracks 为空 = 旧单轨内存文档（legacy validate 路径）；
    // 非空时 tracks 为权威，header/measures 的目标投影须与 target 轨一致（validate 校验）。
    std::vector<Track> tracks;
    std::optional<TargetRef> target;
};

struct LayoutResult {
    ScoreDocument document;
    std::vector<std::string> warnings;
    // 非空 = 文档有损（目标格式表达不了的结构被丢弃或按默认值补）。strict 写出时据此拒绝。
    std::vector<LossyReason> lossy_reasons;
    // 逐小节对齐诊断（--dump 时写 writers/alignment.json；不进目标文件）。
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
// 输出顺序固定可复现（目标格式可表示范围由 writers 层另行校验）。
// tracks 非空时：errors 检查全部 track/staff 的结构与内容不变量；warnings/lossy_reasons/
// incomplete_beats 默认只统计 target 轨的 target staff（保持旧目标-only 输出不变，非目标轨
// 的 present/empty 占位不计为目标 lossy）。tracks 为空 = 旧单轨 legacy 校验（行为不变）。
ScoreValidation validate_score(const ScoreDocument& document);

// 多轨写出选择（T19D）：errors 仍全轨检查；warnings/lossy_reasons/incomplete_beats 汇总所选
// track 的全部 staff。空列表等价默认 target 选择；未知 TrackId 报错。
ScoreValidation validate_score(const ScoreDocument& document,
                               std::span<const common::TrackId> write_tracks);

// 校验 system_break_after：升序显示小节号、落在完整显示格末尾、不能断在末 system。
// 返回错误列表（空=合法）；GP7 与 MusicXML 写出入口共用。
std::vector<std::string> validate_system_breaks(const ScoreDocument& document);

// 中间导出：schema_version=2 的 canonical score_doc.json（不含路径/时间，逐字节稳定）。
// tracks 为空时按旧单轨投影现场合成 target-only canonical 再写出，不修改 document。
common::Json to_json(const ScoreDocument& document);

// 从 score_doc.json 读回；v2 canonical 或 v1/缺失 schema_version 的旧单轨 JSON（迁移成
// target-only 容器）；未知键忽略，缺字段/类型/未知枚举/坏 Pitch 返回 E_WRITE。
Result<ScoreDocument> from_json(const common::Json& json);

// 把全局信息、多小节展开、拍号/调号/反复/结尾映射成 ScoreDocument，并从 staff 符号
// （符头/符干/梁/符尾/休止/附点/连音）推导真实时值、把 TAB 列对齐成 Beat。
// 只有一侧有证据时也写音符：TAB 列没有符头→按默认四分音符补写；符头没有 TAB 列→用
// staff 音高（谱号+调号+临时记号）经调弦换算成弦/品。判不出音高/时值的拍保留 empty
// 占位；所有兜底逐条进 warnings + lossy_reasons（strict 写层据此拒绝）。
// staff_rows（T18B-Consumer）：T17 read_measure_rows 的非目标 kept staff 行；提供时由
// assemble 单源生成非目标轨 StaffMeasure 的 beats/slurs/写谱 pitch（staff-only，无 TAB；
// per-row clef/key，不读 global meta）。空 = 非目标轨保持 present 空占位（T18B 行为）。
// 目标轨内容始终来自 target chain（staff_symbols + TAB），不受 staff_rows 影响。
Result<LayoutResult> assemble_layout(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const WriterMetadata& metadata,
                                     const std::vector<measure::StaffSymbols>& staff_symbols = {},
                                     const std::vector<measure::StaffRowSymbols>& staff_rows = {});

// 写 <dir>/score_doc.json；options.json=false 时不写。
common::Result<void> dump(const ScoreDocument& document, const common::DumpOptions& options);

// 写 <dir>/alignment.json：逐小节 TAB 列 ↔ staff 事件的对齐诊断（只读产物，不进目标文件）。
common::Result<void> dump_alignment(const LayoutResult& layout, const common::DumpOptions& options);

} // namespace aiaomr::assemble
