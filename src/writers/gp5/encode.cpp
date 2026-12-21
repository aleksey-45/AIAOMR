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

// GP5 的弦号：1 = 最高音弦；assemble::ScoreDocument 的弦号 1 = 最低音弦。
int gp_string(int document_string, int string_count) {
    return string_count - document_string + 1;
}

// 小节头 flags：bit0 拍号分子、bit1 分母、bit2 反复起、bit3 反复止、bit4 结尾、bit6 调号、
// bit7 小节线（非单线）。
std::uint8_t measure_header_flags(const assemble::Measure& measure,
                                  const assemble::Measure* previous) {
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
std::uint8_t beat_flags(const assemble::Beat& beat) {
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
};

common::Result<EncodedText> encode_text(const assemble::ScoreHeader& header) {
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
    return text;
}

void write_version(ByteWriter& writer) {
    writer.byte_size_string("FICHIER GUITAR PRO v5.10", 30);
}

void write_info(ByteWriter& writer, const EncodedText& text) {
    writer.int_byte_size_string(text.title);
    writer.int_byte_size_string("");  // subtitle
    writer.int_byte_size_string(text.artist);
    writer.int_byte_size_string("");  // album
    writer.int_byte_size_string("");  // words
    writer.int_byte_size_string("");  // music
    writer.int_byte_size_string("");  // copyright
    writer.int_byte_size_string(text.tabber);
    writer.int_byte_size_string("");  // instructions
    writer.i32(0);                    // notice 条数
}

void write_lyrics(ByteWriter& writer) {
    writer.i32(0);  // trackChoice
    for (int line = 0; line < 5; ++line) {
        writer.i32(1);              // startingMeasure
        writer.int_size_string(""); // lyrics
    }
}

void write_master_effect(ByteWriter& writer) {
    writer.i32(100);   // master volume（PyGuitarPro 缺省补 100）
    writer.i32(0);     // 未使用
    writer.zeros(11);  // 10 段均衡 + gain，全部 0
}

void write_page_setup(ByteWriter& writer) {
    writer.i32(210);  // A4 宽 mm
    writer.i32(297);  // A4 高 mm
    writer.i32(10);   // margin left
    writer.i32(10);   // margin right
    writer.i32(15);   // margin top
    writer.i32(10);   // margin bottom
    writer.i32(100);  // score size proportion * 100
    writer.u8(0xFF);  // header/footer 全部元素（默认 all = 511）
    writer.u8(0x01);  // page number flag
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

// 64 个 MIDI 通道；通道 0/1 用本曲 track 的通道，通道号 9/25/41/57 是打击乐
// （同 MIDI 惯例：channel % 16 == 9），音色写 -1。
void write_midi_channels(ByteWriter& writer) {
    for (int channel = 0; channel < 64; ++channel) {
        if (channel == 0 || channel == 1) {
            writer.i32(33);  // fingered bass
        } else if (channel % 16 == 9) {
            writer.i32(-1);
        } else {
            writer.i32(25);
        }
        writer.i8(from_channel_short(104));  // volume
        writer.i8(from_channel_short(64));   // balance
        writer.i8(from_channel_short(0));    // chorus
        writer.i8(from_channel_short(0));    // reverb
        writer.i8(from_channel_short(0));    // phaser
        writer.i8(from_channel_short(0));    // tremolo
        writer.zeros(2);
    }
}

void write_directions(ByteWriter& writer) {
    for (int sign = 0; sign < 19; ++sign) {
        writer.i16(-1);
    }
}

void write_measure_header_fields(ByteWriter& writer, const assemble::Measure& measure,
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

void write_measure_headers(ByteWriter& writer, const assemble::ScoreDocument& document) {
    const assemble::Measure* previous = nullptr;
    for (const assemble::Measure& measure : document.measures) {
        const std::uint8_t flags = measure_header_flags(measure, previous);
        if (previous != nullptr) {
            writer.zeros(1);  // GP5 每个非首小节在 flags 前留 1 字节
        }
        writer.u8(flags);
        write_measure_header_fields(writer, measure, flags);
        previous = &measure;
    }
}

void write_track(ByteWriter& writer, const assemble::ScoreDocument& document) {
    const assemble::ScoreHeader& header = document.header;
    const int count = header.string_count;
    writer.zeros(1);   // 首轨前的保留字节
    writer.u8(0x08);   // flags1：可见
    writer.byte_size_string("Bass", 40);
    writer.i32(count);
    for (int index = 0; index < 7; ++index) {
        const int value = index < count ? header.tuning[static_cast<std::size_t>(count - 1 - index)]
                                        : 0;
        writer.i32(value);
    }
    writer.i32(1);  // port
    writer.i32(1);  // channel + 1
    writer.i32(2);  // effect channel + 1
    writer.i32(header.fret_count);
    writer.i32(0);  // offset
    writer.u8(255); // color r
    writer.u8(0);   // color g
    writer.u8(0);   // color b
    writer.zeros(1);
    writer.i16(0x43);  // tablature | notation | diagramList
    writer.u8(0);      // auto accentuation
    writer.u8(0);      // bank
    writer.u8(0);      // humanize
    writer.i32(header.clef_transpose);
    // PyGuitarPro 的缺省规则：最低音弦 < A#2(34) 时 secondary transpose 记 12。
    const int secondary = header.tuning.empty() || header.tuning.front() < 35 ? 12 : 0;
    writer.i32(secondary);
    writer.i32(100);  // RSE/图形保留字段：PyGuitarPro 默认 100
    writer.zeros(12); // 保留字节
    writer.i32(-1);  // RSE instrument
    writer.i32(-1);  // unknown
    writer.i32(-1);  // sound bank
    writer.i32(-1);  // effect number
    writer.zeros(4); // 3 段均衡 + gain
    writer.int_byte_size_string("");  // RSE effect
    writer.int_byte_size_string("");  // RSE effect category
    writer.zeros(1);                  // 轨道区结束保留字节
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

void write_note(ByteWriter& writer, const assemble::Note& note, bool hammer) {
    const bool hammer_on = hammer && !has_slide_to(note.slides);
    std::uint8_t flags = 0x20;  // 有 type + fret
    if (note.ghost) {
        flags |= 0x04;
    }
    if (hammer_on || !note.slides.empty()) {
        flags |= 0x08;
    }
    writer.u8(flags);
    writer.u8(note_type_code(note.kind));
    writer.i8(note.kind == assemble::NoteKind::kTie ? 0 : note.fret);
    writer.u8(0);  // GP5 second flags（无 swap accidentals）
    if (hammer_on || !note.slides.empty()) {
        writer.u8(hammer_on ? 0x02 : 0);           // effectsFlags1: hammer/slur bit
        writer.u8(note.slides.empty() ? 0 : 0x08); // slide 位在 effectsFlags2
        if (!note.slides.empty()) {
            writer.u8(slide_mask(note.slides)); // GP5 slide 位掩码
        }
    }
}

common::Result<void> write_beat_text(ByteWriter& writer, const assemble::Beat& beat) {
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

common::Result<void> write_sorted_notes(ByteWriter& writer, const assemble::Beat& beat,
                                        int string_count, bool hammer) {
    if (beat.notes.size() > 7) {
        return common::make_error(common::ErrorCode::kWriteFailed, "beat 音符数超过 7");
    }
    std::array<const assemble::Note*, 7> sorted{};
    std::size_t count = 0;
    for (const assemble::Note& note : beat.notes) {
        sorted[count++] = &note;
    }
    std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count),
              [string_count](const assemble::Note* left, const assemble::Note* right) {
                  return gp_string(left->string, string_count) <
                         gp_string(right->string, string_count);
              });
    for (std::size_t index = 0; index < count; ++index) {
        write_note(writer, *sorted[index], hammer);
    }
    return {};
}

common::Result<void> write_beat(ByteWriter& writer, const assemble::Beat& beat, int string_count,
                                bool hammer) {
    const std::uint8_t flags = beat_flags(beat);
    std::uint8_t string_flags = 0;
    for (const assemble::Note& note : beat.notes) {
        string_flags = static_cast<std::uint8_t>(
            string_flags | (1u << (7 - gp_string(note.string, string_count))));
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
    if (auto sorted = write_sorted_notes(writer, beat, string_count, hammer); !sorted) {
        return sorted.error();
    }
    writer.i16(0);  // GP5 beat display flags
    return {};
}

common::Result<void> write_measures(ByteWriter& writer, const assemble::ScoreDocument& document) {
    const int string_count = document.header.string_count;
    for (const assemble::Measure& measure : document.measures) {
        // 旧 Note.slur 语义：slur 覆盖 [from_beat, to_beat) 的拍、终点不加；按拍传给编码。
        // slur 范围已由 assemble::validate_score 校验，这里信任模型不变量。
        std::vector<std::uint8_t> hammer_beats(measure.beats.size(), 0);
        for (const assemble::SlurSpan& slur : measure.slurs) {
            for (int beat = slur.from_beat; beat < slur.to_beat; ++beat) {
                hammer_beats[static_cast<std::size_t>(beat)] = 1;
            }
        }
        writer.i32(static_cast<std::int32_t>(measure.beats.size()));  // voice 1
        for (std::size_t beat_index = 0; beat_index < measure.beats.size(); ++beat_index) {
            if (auto written = write_beat(writer, measure.beats[beat_index], string_count,
                                          hammer_beats[beat_index] != 0);
                !written) {
                return written.error();
            }
        }
        writer.i32(0);  // voice 2 空
        writer.u8(0);   // line break
    }
    return {};
}

} // namespace

common::Result<std::vector<std::uint8_t>> encode_gp5(const assemble::ScoreDocument& document) {
    auto text = encode_text(document.header);
    if (!text) {
        return text.error();
    }
    ByteWriter writer;
    std::size_t beat_count = 0;
    std::size_t note_count = 0;
    for (const assemble::Measure& measure : document.measures) {
        beat_count += measure.beats.size();
        for (const assemble::Beat& beat : measure.beats) {
            note_count += beat.notes.size();
        }
    }
    // 粗估目标大小，避免 ByteWriter 反复扩容；估小了也只是多几次扩容。
    writer.reserve(1600 + document.measures.size() * 12 + beat_count * 12 + note_count * 6);
    write_version(writer);
    write_info(writer, text.value());
    write_lyrics(writer);
    write_master_effect(writer);
    write_page_setup(writer);
    writer.int_byte_size_string("Moderate");  // tempo name
    writer.i32(document.header.tempo);
    writer.u8(0);  // hide tempo
    // song.key 恒写 C：GP5 的调号以每小节 header 为准，truth 也是 CMajor。
    writer.i8(0);
    writer.i32(0);  // octave
    write_midi_channels(writer);
    write_directions(writer);
    writer.i32(0);  // master reverb
    writer.i32(static_cast<std::int32_t>(document.measures.size()));
    writer.i32(1);  // track count
    write_measure_headers(writer, document);
    write_track(writer, document);
    if (auto written = write_measures(writer, document); !written) {
        return written.error();
    }
    if (!writer.ok()) {
        return common::make_error(common::ErrorCode::kWriteFailed,
                                  "GP5 编码字符串超出长度字段上限（不做截断）");
    }
    return writer.take();
}

}  // namespace aiaomr::writers::detail
