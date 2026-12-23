#include "encode.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "text.hpp"

namespace aiaomr::writers::detail {

// GP5 全小端。所有字符串先转 cp936 再写入。
class ByteWriter {
  public:
    void u8(std::uint8_t value) {
        data_.push_back(value);
    }

    void i8(int value) {
        u8(static_cast<std::uint8_t>(value & 0xFF));
    }

    void i16(int value) {
        u8(static_cast<std::uint8_t>(value & 0xFF));
        u8(static_cast<std::uint8_t>((value >> 8) & 0xFF));
    }

    void i32(std::int32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            u8(static_cast<std::uint8_t>((value >> shift) & 0xFF));
        }
    }

    void raw(std::string_view bytes) {
        data_.insert(data_.end(), bytes.begin(), bytes.end());
    }

    void zeros(std::size_t count) {
        data_.insert(data_.end(), count, 0);
    }

    void reserve(std::size_t capacity) {
        data_.reserve(capacity);
    }

    // GP5 byte-size string：1 字节长度 + 固定 field 宽度（右侧补 0）。
    // 调用方契约：text 必须已按 field 校验长度。helper 不做静默截断——超长只标记
    // overflow（encode_gp5 末尾统一返回 E_WRITE），避免生成“长度字段说谎”的坏文件。
    void byte_size_string(std::string_view text, std::size_t field) {
        if (text.size() > field) {
            overflow_ = true;
        }
        const std::string_view clipped = text.substr(0, std::min(field, text.size()));
        u8(static_cast<std::uint8_t>(clipped.size()));
        raw(clipped);
        zeros(field - clipped.size());
    }

    // GP5 int-byte-size string：I32(len+1) + U8(len) + bytes。
    // 调用方契约：text 长度必须 <= 0xFF（encode_text/write_beat 已先行校验）。
    // 超长只标记 overflow 并返回 E_WRITE，不静默写截断后的短串。
    void int_byte_size_string(std::string_view text) {
        if (text.size() > 0xFF) {
            overflow_ = true;
        }
        const std::string_view clipped = text.substr(0, std::min<std::size_t>(0xFF, text.size()));
        i32(static_cast<std::int32_t>(clipped.size() + 1));
        u8(static_cast<std::uint8_t>(clipped.size()));
        raw(clipped);
    }

    // GP5 int-size string：I32(len) + bytes。
    void int_size_string(std::string_view text) {
        i32(static_cast<std::int32_t>(text.size()));
        raw(text);
    }

    const std::vector<std::uint8_t>& data() const {
        return data_;
    }
    std::vector<std::uint8_t> take() {
        return std::move(data_);
    }
    // false = 有字符串超出 GP5 长度字段容量，调用方必须丢弃本次字节流并返回 E_WRITE。
    bool ok() const {
        return !overflow_;
    }

  private:
    std::vector<std::uint8_t> data_;
    bool overflow_{false};
};

int from_channel_short(int value) {
    return std::min(std::max((value >> 3) - 1, -128), 127) + 1;
}

// GP5 的时值字节：quarter=0，每低八度 -1，每高八度 +1。
int duration_code(assemble::DurationValue value) {
    int code = 0;
    int current = static_cast<int>(value);
    while (current < 4) {
        current *= 2;
        --code;
    }
    while (current > 4) {
        current /= 2;
        ++code;
    }
    return code;
}

std::uint8_t note_type_code(assemble::NoteKind kind) {
    switch (kind) {
    case assemble::NoteKind::kNormal:
        return 1;
    case assemble::NoteKind::kTie:
        return 2;
    case assemble::NoteKind::kDead:
        return 3;
    }
    return 1;
}

// assemble::SlideKind 是语义枚举；这里显式投影回 GP5 note effect 的 slide 位掩码。
std::uint8_t slide_mask(const std::vector<assemble::SlideKind>& slides) {
    std::uint8_t mask = 0;
    for (const assemble::SlideKind slide : slides) {
        switch (slide) {
        case assemble::SlideKind::kShiftSlideTo:
            mask |= 0x01;
            break;
        case assemble::SlideKind::kLegatoSlideTo:
            mask |= 0x02;
            break;
        case assemble::SlideKind::kOutDownwards:
            mask |= 0x04;
            break;
        case assemble::SlideKind::kOutUpwards:
            mask |= 0x08;
            break;
        case assemble::SlideKind::kIntoFromBelow:
            mask |= 0x10;
            break;
        case assemble::SlideKind::kIntoFromAbove:
            mask |= 0x20;
            break;
        }
    }
    return mask;
}

// 小节头 flags：bit0 拍号分子、bit1 分母、bit2 反复起、bit3 反复止、bit4 结尾、bit6 调号、
// bit7 小节线（非单线）。
std::uint8_t measure_header_flags(const Gp5MeasureHeader& measure,
                                  const Gp5MeasureHeader* previous) {
    std::uint8_t flags = 0;
    if (previous == nullptr) {
        flags |= 0x01; // 拍号分子
        flags |= 0x02; // 拍号分母
        flags |= 0x40; // 调号
    } else {
        if (measure.time_beats != previous->time_beats) {
            flags |= 0x01;
        }
        if (measure.time_beat_type != previous->time_beat_type) {
            flags |= 0x02;
        }
        if (measure.key_fifths != previous->key_fifths ||
            measure.key_major != previous->key_major) {
            flags |= 0x40;
        }
    }
    if (measure.repeat_open) {
        flags |= 0x04;
    }
    if (measure.repeat_close >= 0) {
        flags |= 0x08;
    }
    if (measure.repeat_alternative != 0) {
        flags |= 0x10;
    }
    // GP5 header 只有 double 位；kFinal 在装配层按 double 写出并记 warning。
    if (measure.barline != assemble::BarlineStyle::kSingle) {
        flags |= 0x80;
    }
    return flags;
}

// 拍 flags：bit0 附点、bit2 beat text、bit6 非 normal 状态。
std::uint8_t beat_flags(const Gp5Beat& beat) {
    std::uint8_t flags = 0;
    if (beat.dotted) {
        flags |= 0x01;
    }
    if (!beat.text.empty()) {
        flags |= 0x04; // GP5 beat text
    }
    if (beat.kind != assemble::BeatKind::kNormal) {
        flags |= 0x40; // status != normal
    }
    return flags;
}

namespace {

struct EncodedText {
    std::string title;
    std::string artist;
    std::string tabber;
    std::vector<std::string> track_names; // cp936，与 projection.tracks 等长
};

common::Result<EncodedText> encode_text(const assemble::ScoreHeader& header,
                                        const Gp5Projection& projection) {
    EncodedText text;
    auto title = utf8_to_cp936(header.title, "title");
    if (!title) {
        return title.error();
    }
    auto artist = utf8_to_cp936(header.artist, "artist");
    if (!artist) {
        return artist.error();
    }
    auto tabber = utf8_to_cp936(header.tabber, "tabber");
    if (!tabber) {
        return tabber.error();
    }
    // GP5 的 int-byte-size string 只有 1 字节长度；超长必须报错，不能静默截断。
    if (title.value().size() > 0xFF || artist.value().size() > 0xFF ||
        tabber.value().size() > 0xFF) {
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "title/artist/tabber 超过 GP5 的 255 字节上限");
    }
    text.title = title.take();
    text.artist = artist.take();
    text.tabber = tabber.take();
    text.track_names.reserve(projection.tracks.size());
    for (const Gp5Track& track : projection.tracks) {
        auto name = utf8_to_cp936(track.name, "track '" + track.id + "' name");
        if (!name) {
            return name.error();
        }
        // track name 是 1 字节长度 + 40 字节定长槽位；超长必须报错，不能截断成另一个名字。
        if (name.value().size() > 40) {
            return common::make_error(common::ErrorCode::kWriteFailed,
                                      "track '" + track.id + "' 名称超过 GP5 的 40 字节上限");
        }
        text.track_names.push_back(name.take());
    }
    return text;
}

void write_version(ByteWriter& writer) {
    writer.byte_size_string("FICHIER GUITAR PRO v5.10", 30);
}

void write_info(ByteWriter& writer, const EncodedText& text) {
    writer.int_byte_size_string(text.title);
    writer.int_byte_size_string(""); // subtitle
    writer.int_byte_size_string(text.artist);
    writer.int_byte_size_string(""); // album
    writer.int_byte_size_string(""); // words
    writer.int_byte_size_string(""); // music
    writer.int_byte_size_string(""); // copyright
    writer.int_byte_size_string(text.tabber);
    writer.int_byte_size_string(""); // instructions
    writer.i32(0);                   // notice 条数
}

void write_lyrics(ByteWriter& writer) {
    writer.i32(0); // trackChoice
    for (int line = 0; line < 5; ++line) {
        writer.i32(1);              // startingMeasure
        writer.int_size_string(""); // lyrics
    }
}

void write_master_effect(ByteWriter& writer) {
    writer.i32(100);  // master volume（PyGuitarPro 缺省补 100）
    writer.i32(0);    // 未使用
    writer.zeros(11); // 10 段均衡 + gain，全部 0
}

void write_page_setup(ByteWriter& writer) {
    writer.i32(210); // A4 宽 mm
    writer.i32(297); // A4 高 mm
    writer.i32(10);  // margin left
    writer.i32(10);  // margin right
    writer.i32(15);  // margin top
    writer.i32(10);  // margin bottom
    writer.i32(100); // score size proportion * 100
    writer.u8(0xFF); // header/footer 全部元素（默认 all = 511）
    writer.u8(0x01); // page number flag
    writer.int_byte_size_string("%title%");
    writer.int_byte_size_string("%subtitle%");
    writer.int_byte_size_string("%artist%");
    writer.int_byte_size_string("%album%");
    writer.int_byte_size_string("Words by %words%");
    writer.int_byte_size_string("Music by %music%");
    writer.int_byte_size_string("Words & Music by %WORDSMUSIC%");
    writer.int_byte_size_string("Copyright %copyright%");
    writer.int_byte_size_string("All Rights Reserved - International Copyright Secured");
    writer.int_byte_size_string("Page %N%/%P%");
}

// 64 个 MIDI 通道：所选轨的 primary/effect 通道写该轨 GM program；打击乐通道（同 MIDI
// 惯例：channel % 16 == 9）写 -1；其余未用通道写 25。通道分配在投影层已避开打击乐通道。
void write_midi_channels(ByteWriter& writer, const Gp5Projection& projection) {
    std::array<int, 64> programs{};
    for (int channel = 0; channel < 64; ++channel) {
        programs[static_cast<std::size_t>(channel)] = channel % 16 == 9 ? -1 : 25;
    }
    for (const Gp5Track& track : projection.tracks) {
        programs[static_cast<std::size_t>(track.channel)] = track.program;
        programs[static_cast<std::size_t>(track.effect_channel)] = track.program;
    }
    for (int channel = 0; channel < 64; ++channel) {
        writer.i32(programs[static_cast<std::size_t>(channel)]);
        writer.i8(from_channel_short(104)); // volume
        writer.i8(from_channel_short(64));  // balance
        writer.i8(from_channel_short(0));   // chorus
        writer.i8(from_channel_short(0));   // reverb
        writer.i8(from_channel_short(0));   // phaser
        writer.i8(from_channel_short(0));   // tremolo
        writer.zeros(2);
    }
}

void write_directions(ByteWriter& writer) {
    for (int sign = 0; sign < 19; ++sign) {
        writer.i16(-1);
    }
}

void write_measure_header_fields(ByteWriter& writer, const Gp5MeasureHeader& measure,
                                 std::uint8_t flags) {
    if (flags & 0x01) {
        writer.i8(measure.time_beats);
    }
    if (flags & 0x02) {
        writer.i8(measure.time_beat_type);
    }
    if (flags & 0x08) {
        writer.i8(measure.repeat_close + 1);
    }
    if (flags & 0x40) {
        writer.i8(measure.key_fifths);
        writer.i8(measure.key_major ? 0 : 1);
    }
    if (flags & 0x10) {
        writer.u8(static_cast<std::uint8_t>(measure.repeat_alternative & 0xFF));
    }
    if (flags & 0x03) {
        writer.u8(2); // 默认 beam 组
        writer.u8(2);
        writer.u8(2);
        writer.u8(2);
    }
    if ((flags & 0x10) == 0) {
        writer.zeros(1);
    }
    writer.u8(0); // triplet feel
}

// 全曲只写一份 MeasureHeader（多轨共享 key/time/barline/repeat）。
void write_measure_headers(ByteWriter& writer, const std::vector<Gp5MeasureHeader>& headers) {
    const Gp5MeasureHeader* previous = nullptr;
    for (const Gp5MeasureHeader& measure : headers) {
        const std::uint8_t flags = measure_header_flags(measure, previous);
        if (previous != nullptr) {
            writer.zeros(1); // GP5 每个非首小节在 flags 前留 1 字节
        }
        writer.u8(flags);
        write_measure_header_fields(writer, measure, flags);
        previous = &measure;
    }
}

// 单个 track block 的字段（不含首轨前/全部轨后的保留字节）。
void write_track_fields(ByteWriter& writer, const Gp5Track& track, std::string_view name) {
    writer.u8(0x08); // flags1：可见
    writer.byte_size_string(name, 40);
    writer.i32(track.string_count);
    for (int index = 0; index < 7; ++index) {
        const int value =
            index < track.string_count
                ? track.tuning[static_cast<std::size_t>(track.string_count - 1 - index)]
                : 0;
        writer.i32(value);
    }
    writer.i32(1); // port（T05 验证的 port 1；channel 均在首 16 通道内）
    writer.i32(track.channel + 1);
    writer.i32(track.effect_channel + 1);
    writer.i32(track.fret_count);
    writer.i32(0);  // offset
    writer.u8(255); // color r
    writer.u8(0);   // color g
    writer.u8(0);   // color b
    writer.zeros(1);
    // TAB 轨保持 tablature | notation | diagramList (0x43)；staff-only 轨仅 notation (0x02)。
    writer.i16(track.tablature ? 0x43 : 0x02);
    writer.u8(0); // auto accentuation
    writer.u8(0); // bank
    writer.u8(0); // humanize
    writer.i32(track.clef_transpose);
    writer.i32(track.clef_transpose_secondary);
    writer.i32(100);                 // RSE/图形保留字段：PyGuitarPro 默认 100
    writer.zeros(12);                // 保留字节
    writer.i32(-1);                  // RSE instrument
    writer.i32(-1);                  // unknown
    writer.i32(-1);                  // sound bank
    writer.i32(-1);                  // effect number
    writer.zeros(4);                 // 3 段均衡 + gain
    writer.int_byte_size_string(""); // RSE effect
    writer.int_byte_size_string(""); // RSE effect category
}

// shift/legato slideTo 是 pair slide 的起点（由 slides 表达）：旧装配会清掉该起始音的
// hammer 位（origin_note.slur=false），写层按同一语义抑制；单侧 in/out 滑音不清。
bool has_slide_to(const std::vector<assemble::SlideKind>& slides) {
    for (const assemble::SlideKind slide : slides) {
        if (slide == assemble::SlideKind::kShiftSlideTo ||
            slide == assemble::SlideKind::kLegatoSlideTo) {
            return true;
        }
    }
    return false;
}

void write_note(ByteWriter& writer, const Gp5Note& note, bool hammer) {
    const bool hammer_on = hammer && !has_slide_to(note.slides);
    std::uint8_t flags = 0x20; // 有 type + fret
    if (note.ghost) {
        flags |= 0x04;
    }
    if (hammer_on || !note.slides.empty()) {
        flags |= 0x08;
    }
    writer.u8(flags);
    writer.u8(note_type_code(note.kind));
    writer.i8(note.kind == assemble::NoteKind::kTie ? 0 : note.fret);
    writer.u8(0); // GP5 second flags（无 swap accidentals）
    if (hammer_on || !note.slides.empty()) {
        writer.u8(hammer_on ? 0x02 : 0);           // effectsFlags1: hammer/slur bit
        writer.u8(note.slides.empty() ? 0 : 0x08); // slide 位在 effectsFlags2
        if (!note.slides.empty()) {
            writer.u8(slide_mask(note.slides)); // GP5 slide 位掩码
        }
    }
}

common::Result<void> write_beat_text(ByteWriter& writer, const Gp5Beat& beat) {
    if (beat.text.empty()) {
        return {};
    }
    auto encoded = utf8_to_cp936(beat.text, "beat text");
    if (!encoded) {
        return encoded.error();
    }
    if (encoded.value().size() > 0xFF) {
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "beat text 超过 GP5 的 255 字节上限");
    }
    writer.int_byte_size_string(encoded.value());
    return {};
}

common::Result<void> write_sorted_notes(ByteWriter& writer, const Gp5Beat& beat, bool hammer) {
    if (beat.notes.size() > 7) {
        return common::make_error(common::ErrorCode::kWriteFailed, "beat 音符数超过 7");
    }
    // 投影层已按 GP5 弦号升序排好（最高弦在前）。
    for (const Gp5Note& note : beat.notes) {
        write_note(writer, note, hammer);
    }
    return {};
}

common::Result<void> write_beat(ByteWriter& writer, const Gp5Beat& beat, bool hammer) {
    const std::uint8_t flags = beat_flags(beat);
    std::uint8_t string_flags = 0;
    for (const Gp5Note& note : beat.notes) {
        string_flags = static_cast<std::uint8_t>(string_flags | (1u << (7 - note.string)));
    }
    writer.u8(flags);
    if (beat.kind != assemble::BeatKind::kNormal) {
        writer.u8(beat.kind == assemble::BeatKind::kRest ? 2 : 0); // BeatStatus.rest / empty
    }
    writer.i8(duration_code(beat.duration));
    if (auto encoded = write_beat_text(writer, beat); !encoded) {
        return encoded.error();
    }
    writer.u8(string_flags);
    if (auto sorted = write_sorted_notes(writer, beat, hammer); !sorted) {
        return sorted.error();
    }
    writer.i16(0); // GP5 beat display flags
    return {};
}

// 单轨单小节 body：voice1（beats）、voice2（双谱表下谱表；单谱表空）、lineBreak。
common::Result<void> write_track_measure(ByteWriter& writer, const Gp5TrackMeasure& measure) {
    writer.i32(static_cast<std::int32_t>(measure.beats.size())); // voice 1
    for (const Gp5Beat& beat : measure.beats) {
        if (auto written = write_beat(writer, beat, beat.hammer); !written) {
            return written.error();
        }
    }
    writer.i32(static_cast<std::int32_t>(measure.voice2.size())); // voice 2
    for (const Gp5Beat& beat : measure.voice2) {
        if (auto written = write_beat(writer, beat, beat.hammer); !written) {
            return written.error();
        }
    }
    writer.u8(0); // line break
    return {};
}

// measure bodies 按时间优先排列：(m1t1..m1tN, m2t1..m2tN, ...)。
common::Result<void> write_measures(ByteWriter& writer, const Gp5Projection& projection) {
    for (std::size_t measure_index = 0; measure_index < projection.headers.size();
         ++measure_index) {
        for (const Gp5Track& track : projection.tracks) {
            if (auto written = write_track_measure(writer, track.measures[measure_index]);
                !written) {
                return written.error();
            }
        }
    }
    return {};
}

} // namespace

common::Result<std::vector<std::uint8_t>> encode_gp5(const assemble::ScoreHeader& header,
                                                     const Gp5Projection& projection) {
    auto text = encode_text(header, projection);
    if (!text) {
        return text.error();
    }
    ByteWriter writer;
    std::size_t beat_count = 0;
    std::size_t note_count = 0;
    for (const Gp5Track& track : projection.tracks) {
        for (const Gp5TrackMeasure& measure : track.measures) {
            beat_count += measure.beats.size();
            for (const Gp5Beat& beat : measure.beats) {
                note_count += beat.notes.size();
            }
            beat_count += measure.voice2.size();
            for (const Gp5Beat& beat : measure.voice2) {
                note_count += beat.notes.size();
            }
        }
    }
    // 粗估目标大小，避免 ByteWriter 反复扩容；估小了也只是多几次扩容。
    writer.reserve(1600 + projection.headers.size() * 12 + beat_count * 12 + note_count * 6 +
                   projection.tracks.size() * 120);
    write_version(writer);
    write_info(writer, text.value());
    write_lyrics(writer);
    write_master_effect(writer);
    write_page_setup(writer);
    writer.int_byte_size_string("Moderate"); // tempo name
    writer.i32(header.tempo);
    writer.u8(0); // hide tempo
    // song.key 恒写 C：GP5 的调号以每小节 header 为准（共享实调 key 在 headers 里），
    // 与旧单轨字节保持一致。
    writer.i8(0);
    writer.i32(0); // octave
    write_midi_channels(writer, projection);
    write_directions(writer);
    writer.i32(0); // master reverb
    writer.i32(static_cast<std::int32_t>(projection.headers.size()));
    writer.i32(static_cast<std::int32_t>(projection.tracks.size()));
    write_measure_headers(writer, projection.headers);
    // 轨道区：仅首轨前 1 字节占位，全部轨后 1 字节结尾（T05 probe_01）。
    for (std::size_t index = 0; index < projection.tracks.size(); ++index) {
        if (index == 0) {
            writer.zeros(1);
        }
        write_track_fields(writer, projection.tracks[index], text.value().track_names[index]);
    }
    writer.zeros(1);
    if (auto written = write_measures(writer, projection); !written) {
        return written.error();
    }
    if (!writer.ok()) {
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "GP5 编码字符串超出长度字段上限（不做截断）");
    }
    return writer.take();
}

} // namespace aiaomr::writers::detail
