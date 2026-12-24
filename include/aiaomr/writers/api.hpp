#pragma once

// writers 层公共 API（M4）：把 assemble 产出的 ScoreDocument 写成 Guitar Pro 7 (.gp) 或
// MusicXML 4.0，产品统一入口 write_score 默认产出 .gp。
//
// Guitar Pro 7（write_gp7）：纯 C++ ZIP store（VERSION "7.0" + Content/ +
// Content/PartConfiguration + Content/score.gpif）；GPIF XML 直接写写谱/实音音高：TAB 轨
// （string_count>0）Note 用 String=tab.string-1/Fret，非 TAB 轨用 pitched-only
// （ConcertPitch/TransposedPitch/Octave/Tone/Midi，不受固定弦域限制）；canonical track
// 容器按 WriteOptions::tracks 选择写出轨（空 = 目标轨；显式列表去重保序；未知 TrackId /
// 缺 target -> E_WRITE）；Track 下可多 Staff（双谱表），每 bar 最多 4 声部（超出 E_WRITE）；
// 移调写 Track/Transpose；tie 写 Note 级 <Tie origin/destination>，slur 写 Beat 级
// <Legato origin/destination> 链。表达不了的装配内容默认降级写出并标 lossy，strict 时写层
// 拒绝。MusicXML 4.0 直接写写谱音高/调号/谱号/结构。
// 模型/装配/JSON 在 assemble 层；实现纯 C++，alphaTab/MuseScore 仅作测试/评估的开发期 oracle。

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"

namespace aiaomr::writers {

using common::Result;

// 写出选项。strict=true 时任何 lossy（空小节/未读出 beat/时值合计不符/装配降级）
// 都返回 E_WRITE 且不落盘；默认 false，写文件并在结果里标记 lossy。
struct WriteOptions {
    bool strict{false};
    // 写出轨选择（仅 canonical track 容器）：空 = 默认 target-only（tracks 为空时走旧单轨
    // 路径）；非空 = 按 TrackId 顺序写多轨（去重保序，可只写任意子集；未知 id -> E_WRITE）。
    // "all" 由调用方展开；旧单轨文档不接受显式选择。
    std::vector<common::TrackId> tracks;
};

// 写出结果。roundtrip 不在这里：产品运行链没有 .gp reader，读回是测试/assessment 用
// 开发期 oracle（alphaTab / MuseScore）跑的验收门。
struct WriteResult {
    std::string output_path;
    std::uint64_t bytes{0};
    int measures{0};
    int tracks{0};           // 写出的轨数（旧单轨 = 1）
    int incomplete_beats{0}; // kEmpty 的数量；>0 表示文件可打开但需要人工改
    std::vector<std::string> warnings;
    // 非空 = 写出的文件与输入文档不是等价保真（子集降级/空小节/未读出 beat/时值不符）。
    std::vector<assemble::LossyReason> lossy_reasons;
    bool lossy{false};
};

// MusicXML 4.0 score-partwise：直接写写谱音高/调号/谱号/结构与多谱表；options.tracks 同
// write_gp7 的轨道选择语义；transpose_semitones 写成 <transpose><chromatic>。
Result<WriteResult> write_musicxml(const assemble::ScoreDocument& document,
                                   const std::filesystem::path& output_path,
                                   const WriteOptions& options = {});

// Guitar Pro 7/8（.gp）：纯 C++ ZIP store 容器（VERSION "7.0" + Content/ +
// Content/PartConfiguration + Content/score.gpif），GPIF XML 直接写写谱/实音音高：TAB 轨
// （string_count>0）Note 用 String=tab.string-1/Fret；非 TAB 轨用 pitched-only
// （ConcertPitch/TransposedPitch/Octave/Tone/Midi，不受固定弦域限制）；Track 下可多 Staff
// （双谱表），每 bar 最多 4 声部（超出 E_WRITE）；移调写 Track/Transpose；
// ConcertPitch/Midi=实音(written+transpose)、TransposedPitch=写谱拼写；tie 写 Note 级
// <Tie origin/destination>（同 track/staff/voice 紧邻前一拍同音高起点，链中间音两者皆 true）。
// slur 写 Beat 级 <Legato origin/destination> 链（起点 T/F、中间 T/T、终点 F/T；端点 voice 相同，
// 只标该 voice 的拍；SlurKind 全写 Legato、不写 Hopo*；端点 voice 不同/非法/重叠合并 lossy）；
// key 冲突、ghost/slide/dead/barline/repeat/navigation lossy（调弦/谱号仅 warning）；strict 拒绝。
Result<WriteResult> write_gp7(const assemble::ScoreDocument& document,
                              const std::filesystem::path& output_path,
                              const WriteOptions& options = {});

// 统一写出入口的产物：装配结果（--dump 用）与合并两侧 lossy/warnings 后的写出摘要。
struct ScoreWriteResult {
    assemble::LayoutResult layout;
    WriteResult write;
};

// 统一写出入口（产品路径）：assemble_layout -> 合并装配 lossy/warnings（排在前）-> write_gp7。
// 直接 API 与 CLI 共用这一份合并/strict 逻辑；strict 时任一侧有损都返回 E_WRITE 且不落盘。
// staff_symbols 可省略或传空向量：没有 staff 节奏证据时按 TAB 列/默认四分兜底并逐条记 lossy，
// 不越界、不猜休止。staff_rows（T19B）：T17 逐 kept staff 行内容；空=非目标轨空占位。
Result<ScoreWriteResult> write_score(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const assemble::WriterMetadata& metadata,
                                     const std::filesystem::path& output_path,
                                     const WriteOptions& options = {},
                                     const std::vector<measure::StaffSymbols>& staff_symbols = {},
                                     const std::vector<measure::StaffRowSymbols>& staff_rows = {});

// 已装配 LayoutResult 的直接写出：复用同一合并/strict 逻辑，返回含两侧合并结果的 WriteResult。
Result<WriteResult> write_score(const assemble::LayoutResult& layout,
                                const std::filesystem::path& output_path,
                                const WriteOptions& options = {});

} // namespace aiaomr::writers
