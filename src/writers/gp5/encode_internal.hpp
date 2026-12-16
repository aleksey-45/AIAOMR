#pragma once

// writers gp5 编码内部 helper：字节写入器与小节头/拍 flags 纯函数。
// 只供 encode.cpp 与 writers 单测使用；不跨层暴露，公共 API 不变。

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"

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

int from_channel_short(int value);

// GP5 的时值字节：quarter=0，每低八度 -1，每高八度 +1。
int duration_code(DurationValue value);

std::uint8_t note_type_code(NoteKind kind);

std::uint8_t slide_mask(const std::vector<SlideKind>& slides);

// GP5 的弦号：1 = 最高音弦；ScoreDocument 的弦号 1 = 最低音弦。
int gp_string(int document_string, int string_count);

// 小节头 flags：bit0 拍号分子、bit1 分母、bit2 反复起、bit3 反复止、bit4 结尾、bit6 调号、
// bit7 小节线（非单线）。
std::uint8_t measure_header_flags(const Measure& measure, const Measure* previous);

// 拍 flags：bit0 附点、bit2 beat text、bit6 非 normal 状态。
std::uint8_t beat_flags(const Beat& beat);

} // namespace aiaomr::writers::detail
