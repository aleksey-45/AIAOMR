#pragma once

// writers/gp5 内部：把 assemble::ScoreDocument（canonical tracks 或旧单轨文档）投影成
// GP5 可编码的形状：所选轨、实音音高、全局实调 key、虚拟 7 弦网格、通道/program、逐轨
// 小节内容。这里不写字节；模型不变量与 GP5 可表示范围已由 write_gp5 先行校验。

#include <optional>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"

namespace aiaomr::writers::detail {

// 写出轨数上限：首 16 个 MIDI 通道内 primary/effect 成对并避开打击乐通道 9（channel%16==9）
// 只剩 7 对；跨端口（channel>=16）分配 T05 未验证，不猜。
constexpr int kMaxGp5Tracks = 7;

// 非 TAB 轨虚拟 7 弦网格（GP5 弦序 1 = 最高弦）：高→低。T05 报告 §3；fret 0..36 覆盖
// MIDI 0..127（实际最大 fret 19）。真实 TAB 轨不套此网格。
constexpr int kVirtualStringCount = 7;
constexpr int kVirtualFretCount = 36;
inline constexpr int kVirtualTuningHighToLow[kVirtualStringCount] = {108, 90, 72, 54, 36, 18, 0};

// GP5 音符：string 1 = 最高弦（GP5 口径；assemble 的 TAB string 1 = 最低弦，已换算）。
struct Gp5Note {
    int string{0};
    int fret{0};
    assemble::NoteKind kind{assemble::NoteKind::kNormal};
    bool ghost{false};
    std::vector<assemble::SlideKind> slides;
};

struct Gp5Beat {
    assemble::DurationValue duration{assemble::DurationValue::kQuarter};
    bool dotted{false};
    assemble::BeatKind kind{assemble::BeatKind::kNormal};
    std::string text;
    std::vector<Gp5Note> notes; // 按 GP5 弦号升序（最高弦在前）
    bool hammer{false};         // slur 投影：本拍标 hammer/legato 位
};

// 一轨在一个物理小节里的内容；beats 为空 = 空小节（也用于 present=false 的缺席占位：
// GP5 每轨每小节必有 measure body，缺席写 0 beat，不补休止/音符）。
// beats = GP5 voice 1（单谱表轨唯一 voice；双谱表轨为 staff 0 上谱表）；
// voice2 = 双谱表轨 staff 1 下谱表（单谱表轨为空 = GP5 voice 2 空）。
struct Gp5TrackMeasure {
    std::vector<Gp5Beat> beats;
    std::vector<Gp5Beat> voice2;
};

// 共享 MeasureHeader（time/key/barline/repeat 跨轨共享）。
struct Gp5MeasureHeader {
    int time_beats{4};
    int time_beat_type{4};
    int key_fifths{0};
    bool key_major{true};
    assemble::BarlineStyle barline{assemble::BarlineStyle::kSingle};
    bool repeat_open{false};
    int repeat_close{-1};
    int repeat_alternative{0};
};

struct Gp5Track {
    std::string id;   // 仅用于错误文案，不进 GP5
    std::string name; // UTF-8；encode 时转 cp936 并校验 40 字节上限
    bool tablature{false};
    int string_count{0};
    std::vector<int> tuning; // 低音弦在前（与 assemble 口径一致；encode 时反转为 GP5 槽位）
    int fret_count{24};
    int clef_transpose{0};
    int clef_transpose_secondary{0};
    int channel{0};
    int effect_channel{1};
    int program{25};
    std::vector<Gp5TrackMeasure> measures; // 与 headers 等长
};

struct Gp5Projection {
    std::vector<Gp5MeasureHeader> headers;
    std::vector<Gp5Track> tracks;
    std::vector<std::string> warnings;
    std::vector<assemble::LossyReason> lossy_reasons;
};

// 解析写出轨：旧单轨文档（tracks 为空）返回空列表；canonical 选择为空 = target 轨；
// 显式列表按顺序去重（调用方已去重时等价）。未知 TrackId / 缺 target 返回 E_WRITE。
common::Result<std::vector<const assemble::Track*>>
resolve_write_tracks(const assemble::ScoreDocument& document,
                     std::span<const common::TrackId> write_tracks);

// 每轨的 GM program：显式 program 优先；否则按 instrument 默认（表内缺省见 project.cpp）。
// 返回 nullopt = 该乐器没有可用的缺省 program（unknown/drums；assemble validate 已拒绝）。
std::optional<int> resolve_program(const assemble::TrackHeader& header);

// 写谱 key fifths → 实调 fifths 的移调量：按移调半音数在五度圈上的拼写（八度不改变），
// 例如 -2 → -2（Bb 乐器）、-9 → -3（Eb 大六度）、-14 → -2、-21 → -3、-12 → 0。
int transpose_key_fifths_shift(int semitones);

// 投影整份文档。选择为空 = 旧单轨路径（tracks 为空）或 canonical target-only。
// 返回的错误只来自投影语义（实调 key 冲突/越界、虚拟网格不可表示、staff-only 滑音等）。
common::Result<Gp5Projection> project_gp5(const assemble::ScoreDocument& document,
                                          std::span<const common::TrackId> write_tracks);

} // namespace aiaomr::writers::detail
