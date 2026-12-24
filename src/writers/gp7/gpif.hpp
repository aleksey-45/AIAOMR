#pragma once

// writers/gp7 内部：把 assemble::ScoreDocument（canonical tracks 或旧单轨文档）投影成 GPIF
// 值对象并生成 Content/score.gpif 与 Content/PartConfiguration。这里不写 ZIP/文件；
// 模型不变量由 assemble::validate_score 负责，GP7 可表示范围由 validate_gp7_format 与投影
// 自身检查（tempo/program/声部数/tab/音高范围）。
//
// 结构以 build/tmp/migration_phase0 的 Python 原型（alphaTab 1.9.0 + MuseScore 4.7.8 读回
// 验证）为准；tie/slur/移调口径见 gpif.cpp 顶部注释。

#include <array>
#include <span>
#include <string>
#include <vector>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/common/instrument.hpp"
#include "aiaomr/common/pitch.hpp"

namespace aiaomr::writers::detail {

struct WrittenKey {
    int fifths{0};
    bool major{true};
};

// 一个 GPIF Note 的投影：实音/写谱音高、TAB 位置（string=-1 表示 pitched-only）、tie 位。
struct ProjectNote {
    common::Pitch concert;    // ConcertPitch：实音拼写（GPIF octave = 科学音高 + 1）
    common::Pitch transposed; // TransposedPitch：写谱拼写
    int sounding{0};          // 实音 MIDI（Midi / Octave+Tone）
    int written{0};           // 写谱 MIDI（tie 同音高匹配）
    int string{-1};           // GPIF String：0 基、tuning 低→高；-1 = pitched-only
    int fret{0};
    assemble::NoteKind kind{assemble::NoteKind::kNormal};
    bool tie_origin{false};
    bool tie_destination{false};
};

struct ProjectBeat {
    assemble::DurationValue duration{assemble::DurationValue::kQuarter};
    bool dotted{false};
    bool legato_origin{false};      // Beat 级 <Legato origin>：slur 链起点/中间
    bool legato_destination{false}; // Beat 级 <Legato destination>：slur 链中间/终点
    std::string text;               // FreeText；kEmpty 必有非空标记
    std::vector<ProjectNote> notes;
};

struct ProjectBar {
    skeleton::Clef clef{skeleton::Clef::kTreble};
    std::array<std::vector<ProjectBeat>, 4> voices; // 下标 = Beat.voice（0..3）
};

struct ProjectTrack {
    std::string name;
    common::Instrument instrument{common::Instrument::kUnknown};
    int program{0};
    int transpose{0};
    bool tablature{false};
    int fret_count{24};
    int staff_count{1};
    std::vector<int> tuning;                   // 低→高；非 TAB 轨为占位
    std::vector<std::vector<ProjectBar>> bars; // [measure][staff]
};

struct Gp7Projection {
    std::vector<ProjectTrack> tracks;
    std::vector<WrittenKey> keys; // 每物理小节的全局写谱 key
    std::vector<std::string> warnings;
    std::vector<assemble::LossyReason> lossy_reasons;
};

// GP7 可表示范围：tempo 30..320、旧单轨头部（string_count/tuning/fret_count/clef_transpose）、
// 所选轨 GM program（0..127 或可解析缺省）。声部数/tab/音高范围在 project_gp7 检查。
std::vector<std::string> validate_gp7_format(const assemble::ScoreDocument& document,
                                             std::span<const common::TrackId> write_tracks);

// 投影整份文档：选择为空 = canonical target 轨或旧单轨文档；显式选择按 TrackId。
// 前置条件：write_gp7 已通过 validate_score 与 validate_gp7_format（fifths 越界、非法 slur
// 范围、缺省 program 缺失由它们拒绝）。返回的错误：beat.voice 超出 0..3、TAB 缺 tab、缺
// written_pitch、音高越界（validate 只覆盖 voice 0/1；legacy 需由 tab 回推写谱音高）。
// slur 展开为 Beat 级 Legato 链（按端点 voice 过滤中间拍；端点 voice 不同/重叠合并记 lossy；
// 范围非法不会到达投影）。warnings/lossy_reasons 还覆盖 key 冲突（按首个 known key 写）/key
// 未知/ghost/slide/dead/barline/repeat/未匹配 tie（未知谱号/非 TAB 调弦占位仅 warning），顺序固定。
common::Result<Gp7Projection> project_gp7(const assemble::ScoreDocument& document,
                                          std::span<const common::TrackId> write_tracks);

// alphaTab Gp7Exporter 的 Content/PartConfiguration：view0=全轨，随后每轨单轨 view；
// 每个 track 一个 flag 字节（bit0 五线谱、bit1 TAB）。
std::string build_part_configuration(const std::vector<ProjectTrack>& tracks);

// 生成完整 GPIF XML（GPIF > Score/MasterTrack/Tracks/MasterBars/Bars/Voices/Beats/Notes/
// Rhythms）；所有自由文本走 CDATA（内部 "]]>" 拆分）。
std::string build_gpif(const assemble::ScoreDocument& document, const Gp7Projection& projection);

} // namespace aiaomr::writers::detail
