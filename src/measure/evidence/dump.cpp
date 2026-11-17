#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include "../internal.hpp"
#include "../tab_digits.hpp"

// 中间导出：measure.json + measure_XXX.overlay.png。
// M3a 的 overlay 是无标注底图；M3b 起在底图上画 TAB 数字块框 + 读数字符（颜色/线宽按
// docs/spec/manual_review_spec.md §1.5/§2），保证人工审核能直接对照裁片。
// 所有绘制只用整数坐标与固定颜色，输出可复现（两跑逐字节一致）。

namespace aiaomr::measure {
namespace {

namespace fs = std::filesystem;

struct Rgb {
    uint8_t r{0};
    uint8_t g{0};
    uint8_t b{0};
};

Rgb rgb_of(const std::string& hex) {
    // 只支持 #RRGGBB（本文件内的固定颜色表）；异常时回落低置信黄。
    if (hex.size() != 7 || hex.front() != '#') {
        return Rgb{0xFF, 0xD4, 0x00};
    }
    const auto nibble = [](char value) -> int {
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
    };
    Rgb color;
    color.r = static_cast<uint8_t>((nibble(hex[1]) << 4) | nibble(hex[2]));
    color.g = static_cast<uint8_t>((nibble(hex[3]) << 4) | nibble(hex[4]));
    color.b = static_cast<uint8_t>((nibble(hex[5]) << 4) | nibble(hex[6]));
    return color;
}

void set_pixel(common::Image& image, int x, int y, const Rgb& color) {
    if (x < 0 || x >= image.width || y < 0 || y >= image.height) {
        return;
    }
    uint8_t* pixel = image.pixel(x, y);
    if (image.channels == 1) {
        pixel[0] = static_cast<uint8_t>(
            (static_cast<int>(color.r) + color.g + color.b) / 3);
        return;
    }
    pixel[0] = color.r;
    pixel[1] = color.g;
    pixel[2] = color.b;
}

// 外接框 2 px（manual_review_spec §1.5：TAB 数字块外接框 2 px）。
void draw_rect(common::Image& image, const common::Rect& box, const Rgb& color) {
    constexpr int kThickness = 2;
    for (int thickness = 0; thickness < kThickness; ++thickness) {
        const int left = box.x - thickness;
        const int top = box.y - thickness;
        const int right = box.x1() + thickness - 1;
        const int bottom = box.y1() + thickness - 1;
        for (int x = left; x <= right; ++x) {
            set_pixel(image, x, top, color);
            set_pixel(image, x, bottom, color);
        }
        for (int y = top; y <= bottom; ++y) {
            set_pixel(image, left, y, color);
            set_pixel(image, right, y, color);
        }
    }
}

// 5x7 点阵（行优先，bit4..bit0）。只覆盖 overlay 需要的字符。
const std::array<std::array<uint8_t, 7>, 14>& glyph_font() {
    // 下标顺序：0-9、(、)、?、x。
    static const std::array<std::array<uint8_t, 7>, 14> font = {{
        {{0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},  // 0
        {{0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},  // 1
        {{0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},  // 2
        {{0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E}},  // 3
        {{0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},  // 4
        {{0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},  // 5
        {{0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},  // 6
        {{0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},  // 7
        {{0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},  // 8
        {{0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},  // 9
        {{0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02}},  // (
        {{0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}},  // )
        {{0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}},  // ?
        {{0x00, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x00}},  // x
    }};
    return font;
}

int font_index(char character) {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character == '(') {
        return 10;
    }
    if (character == ')') {
        return 11;
    }
    if (character == 'x') {
        return 13;
    }
    return 12;  // '?'
}

// 标签画在框左上角外侧；越界时下移/左移，保证不出画布。
void draw_label(common::Image& image, const common::Rect& box, std::string_view text,
                const Rgb& color) {
    constexpr int kScale = 2;
    const int char_width = 5 * kScale + kScale;
    const int text_width = static_cast<int>(text.size()) * char_width;
    const int text_height = 7 * kScale;
    int left = box.x;
    int top = box.y - text_height - 2;
    if (top < 0) {
        top = box.y1() + 2;
    }
    if (top + text_height > image.height) {
        top = std::max(0, image.height - text_height);
    }
    if (left + text_width > image.width) {
        left = std::max(0, image.width - text_width);
    }
    const auto& font = glyph_font();
    for (std::size_t index = 0; index < text.size(); ++index) {
        const auto& bitmap = font[static_cast<std::size_t>(font_index(text[index]))];
        for (int row = 0; row < 7; ++row) {
            for (int column = 0; column < 5; ++column) {
                if (((bitmap[static_cast<std::size_t>(row)] >> (4 - column)) & 1) == 0) {
                    continue;
                }
                for (int dy = 0; dy < kScale; ++dy) {
                    for (int dx = 0; dx < kScale; ++dx) {
                        set_pixel(image, left + static_cast<int>(index) * char_width +
                                             column * kScale + dx,
                                  top + row * kScale + dy, color);
                    }
                }
            }
        }
    }
}

std::string block_text(const detail::TabBlock& block) {
    if (!block.readable) {
        return "?";
    }
    std::string text = std::to_string(block.value);
    if (block.tied) {
        text = "(" + text + ")";
    }
    return text;
}

// TAB 证据框与重扫块按外接框匹配（同源同输入，正常情况下逐块一致）。
bool same_box(const common::Rect& left, const common::Rect& right) {
    return left.x == right.x && left.y == right.y && left.width == right.width &&
           left.height == right.height;
}

}  // namespace

namespace detail {

const MeasureFrame* find_frame(const MeasureResult& result, int index) {
    for (const MeasureFrame& frame : result.frames) {
        if (frame.index == index) {
            return &frame;
        }
    }
    return nullptr;
}

std::string evidence_color(const std::string& kind) {
    // docs/spec/manual_review_spec.md §1.5（measure）+ §5 kind 枚举。
    if (kind == "tab_digit") {
        return "#F28C28";  // TAB 数字块：橙
    }
    if (kind == "tab_tie" || kind == "tie") {
        return "#00ACC1";  // 连音：青
    }
    if (kind == "head") {
        return "#FF0000";
    }
    if (kind == "stem") {
        return "#1E88E5";
    }
    if (kind == "beam") {
        return "#8E24AA";
    }
    if (kind == "flag") {
        return "#D81B60";
    }
    if (kind == "dot") {
        return "#FDD835";
    }
    if (kind == "rest") {
        return "#43A047";
    }
    return "#FFD400";  // 低置信 / 未知 kind
}

void overlay_tab_blocks(const MeasureFrame& frame, const MeasureData& data,
                        common::Image& image) {
    if (frame.image.empty() || frame.image.pixels.size() != image.pixels.size()) {
        return;
    }
    MeasureContext context;
    context.strings = static_cast<int>(frame.tab_lines.size());
    context.ticks_per_beat = 1;
    context.beats_per_measure = 1;
    context.video_scale = false;
    context.deg = frame.deg;
    const TabScan scan = scan_tab_digits(frame.image, frame.tab_lines, context, ReadOptions{});
    for (const Evidence& evidence : data.evidence) {
        const Rgb color = rgb_of(evidence_color(evidence.kind));
        draw_rect(image, evidence.box, color);
        std::string text;
        for (const TabBlock& block : scan.blocks) {
            if (same_box(block.box, evidence.box)) {
                text = block_text(block);
                break;
            }
        }
        if (!text.empty()) {
            draw_label(image, evidence.box, text, color);
        }
    }
}

bool write_result_json(const MeasureResult& result, const fs::path& path) {
    if (!path.parent_path().empty()) {
        std::error_code ignored;
        fs::create_directories(path.parent_path(), ignored);
    }
    std::ofstream stream(path, std::ios::binary);
    if (!stream) {
        return false;
    }
    stream << common::write_json_string(to_json(result)) << "\n";
    return static_cast<bool>(stream);
}

bool write_result_overlays(const MeasureResult& result, const fs::path& dir) {
    std::error_code ignored;
    fs::create_directories(dir, ignored);
    bool ok = true;
    for (const MeasureData& data : result.measures) {
        const MeasureFrame* frame = find_frame(result, data.index);
        if (frame == nullptr || frame->image.empty()) {
            ok = false;
            continue;
        }
        common::Image image = frame->image;  // 副本：底图 + 标注一起写出
        overlay_tab_blocks(*frame, data, image);
        const auto written = common::encode_png(image, dir / overlay_file_name(data.index));
        ok = ok && static_cast<bool>(written);
    }
    return ok;
}

}  // namespace detail

void dump(const MeasureResult& result, const common::DumpOptions& options) {
    std::error_code ignored;
    fs::create_directories(options.dir, ignored);
    if (options.json) {
        (void)detail::write_result_json(result, options.dir / "measure.json");
    }
    if (options.images) {
        (void)detail::write_result_overlays(result, options.dir);
    }
}

}  // namespace aiaomr::measure
