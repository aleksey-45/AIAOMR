#include "zip.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aiaomr::writers::detail {
namespace {

void append_le16(std::string& out, std::uint16_t value) {
    out += static_cast<char>(value & 0xFFu);
    out += static_cast<char>((value >> 8) & 0xFFu);
}

void append_le32(std::string& out, std::uint32_t value) {
    out += static_cast<char>(value & 0xFFu);
    out += static_cast<char>((value >> 8) & 0xFFu);
    out += static_cast<char>((value >> 16) & 0xFFu);
    out += static_cast<char>((value >> 24) & 0xFFu);
}

// IEEE 802.3 CRC32（多项式 0xEDB88320 反射）。GPIF 只有几百 KB，逐位实现足够。
std::uint32_t crc32(std::string_view data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const char raw : data) {
        crc ^= static_cast<std::uint8_t>(raw);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

} // namespace

std::string build_zip(const std::vector<std::pair<std::string, std::string>>& entries) {
    constexpr std::uint16_t kVersion = 20;       // 2.0：store
    constexpr std::uint16_t kUtf8Flag = 0x0800u; // 文件名 UTF-8
    constexpr std::uint16_t kDosDate = 0x0021u;  // 1980-01-01，保证输出确定
    std::string out;
    std::string central;
    for (const auto& [name, data] : entries) {
        const std::uint32_t crc = crc32(data);
        const std::uint32_t size = static_cast<std::uint32_t>(data.size());
        const std::uint32_t offset = static_cast<std::uint32_t>(out.size());
        // local file header
        append_le32(out, 0x04034B50u);
        append_le16(out, kVersion);
        append_le16(out, kUtf8Flag);
        append_le16(out, 0); // compression method: store
        append_le16(out, 0); // mod time
        append_le16(out, kDosDate);
        append_le32(out, crc);
        append_le32(out, size); // compressed size
        append_le32(out, size); // uncompressed size
        append_le16(out, static_cast<std::uint16_t>(name.size()));
        append_le16(out, 0); // extra length
        out += name;
        out += data;

        // central directory file header
        append_le32(central, 0x02014B50u);
        append_le16(central, kVersion); // version made by
        append_le16(central, kVersion); // version needed
        append_le16(central, kUtf8Flag);
        append_le16(central, 0); // method: store
        append_le16(central, 0); // time
        append_le16(central, kDosDate);
        append_le32(central, crc);
        append_le32(central, size);
        append_le32(central, size);
        append_le16(central, static_cast<std::uint16_t>(name.size()));
        append_le16(central, 0); // extra length
        append_le16(central, 0); // comment length
        append_le16(central, 0); // disk number start
        append_le16(central, 0); // internal attrs
        append_le32(central, 0); // external attrs
        append_le32(central, offset);
        central += name;
    }
    const std::uint32_t central_offset = static_cast<std::uint32_t>(out.size());
    out += central;
    // end of central directory
    append_le32(out, 0x06054B50u);
    append_le16(out, 0); // disk number
    append_le16(out, 0); // central directory disk
    append_le16(out, static_cast<std::uint16_t>(entries.size()));
    append_le16(out, static_cast<std::uint16_t>(entries.size()));
    append_le32(out, static_cast<std::uint32_t>(central.size()));
    append_le32(out, central_offset);
    append_le16(out, 0); // comment length
    return out;
}

} // namespace aiaomr::writers::detail
