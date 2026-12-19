#include "aiaomr/common/glyph_template.hpp"

#include <cstddef>

namespace aiaomr::common {
namespace {

int hex_nibble(char value) {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return 0;
}

} // namespace

std::vector<float> decode_glyph_template(const GlyphTemplate& glyph) {
    const std::size_t count =
        static_cast<std::size_t>(glyph.width) * static_cast<std::size_t>(glyph.height);
    std::vector<float> canvas(count, 0.0f);
    if (glyph.hex.empty() || count == 0) {
        return canvas;
    }
    if (glyph.encoding == GlyphTemplateEncoding::kBinaryPacked) {
        const std::size_t byte_count = glyph.hex.size() / 2;
        for (std::size_t index = 0; index < count; ++index) {
            const std::size_t byte_index = index / 8;
            if (byte_index >= byte_count) {
                break;
            }
            const int byte = (hex_nibble(glyph.hex[byte_index * 2]) << 4) |
                             hex_nibble(glyph.hex[byte_index * 2 + 1]);
            canvas[index] = ((byte >> (7 - static_cast<int>(index % 8))) & 1) != 0 ? 1.0f : 0.0f;
        }
        return canvas;
    }
    if (glyph.encoding == GlyphTemplateEncoding::kSoftNibble) {
        for (std::size_t index = 0; index < count && index < glyph.hex.size(); ++index) {
            canvas[index] = static_cast<float>(hex_nibble(glyph.hex[index])) / 15.0f;
        }
        return canvas;
    }
    for (std::size_t index = 0; index < count; ++index) {
        const std::size_t offset = index * 2;
        if (offset + 1 >= glyph.hex.size()) {
            break;
        }
        const int value = (hex_nibble(glyph.hex[offset]) << 4) | hex_nibble(glyph.hex[offset + 1]);
        canvas[index] = static_cast<float>(static_cast<double>(value) / 63.0);
    }
    return canvas;
}

} // namespace aiaomr::common
