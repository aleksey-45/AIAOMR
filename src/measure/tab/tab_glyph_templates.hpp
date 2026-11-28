#pragma once

// TAB 品数字形模板数据（M3b）：纯数据表 + 访问器，判据/分类逻辑在 tab_glyphs.cpp。
// 内部头，只允许 src/measure/ 内 include。

#include <array>
#include <string_view>
#include <vector>

namespace aiaomr::measure::detail {

// 印刷号 0-9 的 16x24 二值模板：每 8 像素打包成 1 字节、高位在前（旧 v0 np.unpackbits 口径），
// 共 96 字节 = 192 个 hex 字符/数字。
const std::array<std::string_view, 10>& old_digit_hex();

// 实测软模板：16x24 灰度、6bit 量化（每像素 2 个 hex 字符，0x00–0x3f），行优先 768 字符/张。
// 每个数字 1–5 个 k-means 变体（P 最多 3，V 最多 5）。
struct SoftTemplateHex {
    int digit{0};
    std::string_view hex;
};
// P 三曲实测软模板（P 尺度）。
const std::vector<SoftTemplateHex>& soft_digit_hex();
// V/hanabi 视频尺度实测软模板（V 尺度；标定集=评测集的限制见 .cpp 注释）。
const std::vector<SoftTemplateHex>& video_soft_digit_hex();
// 本项目刻印 SVG 字形（assets/glyphs，旧 Python v0 资产迁移）生成的 0-9 软模板；
// thin 为细笔画变体（V 视频尺度用）。生成脚本：tools/gen_tab_glyph_templates.py。
const std::vector<SoftTemplateHex>& svg_soft_digit_hex();
const std::vector<SoftTemplateHex>& svg_thin_digit_hex();
// 闷音 X 模板（标签 10）。
const std::vector<SoftTemplateHex>& svg_mute_digit_hex();
const std::vector<SoftTemplateHex>& svg_mute_thin_digit_hex();


}  // namespace aiaomr::measure::detail
