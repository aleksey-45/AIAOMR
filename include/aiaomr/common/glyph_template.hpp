#pragma once

// 16x24 归一化字形模板的统一存储记录与解码入口。
// 只描述字形数据本身；各层仍按自己的任务选择匹配算法（cosine / 1px 容差等）。

#include <string_view>
#include <vector>

namespace aiaomr::common {

enum class GlyphTemplateEncoding {
    kBinaryPacked, // 每 8 像素 1 字节，高位在前（16x24 = 96 字节 = 192 hex）
    kSoftNibble,   // 每像素 1 个 hex（4bit，0..15）
    kSoft6Bit,     // 每像素 2 个 hex（6bit，0x00..0x3f）
};

struct GlyphTemplate {
    int width{0};
    int height{0};
    int label{-1};
    GlyphTemplateEncoding encoding{GlyphTemplateEncoding::kBinaryPacked};
    std::string_view hex;
};

// 解码为行优先 0..1 float 画布（width*height 个元素）。
// 空/过短 hex 按 0 填充；空 hex 时返回全零画布。
std::vector<float> decode_glyph_template(const GlyphTemplate& glyph);

} // namespace aiaomr::common
