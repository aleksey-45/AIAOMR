#pragma once

// 小节内临时记号（♯/♭/♮）模板：真实排版字形，纯谱线像素已擦、跨线厚笔保留。
// 模板数据由 tools/gen_accidental_templates.py 生成；只允许 src/measure/staff/ 内 include。

namespace aiaomr::measure::detail::staff {

struct GlyphTemplate {
    int width{0};
    int height{0};
    const char* const* rows{nullptr};
};

const GlyphTemplate& sharp_template();
const GlyphTemplate& flat_template();
const GlyphTemplate& natural_template();

}  // namespace aiaomr::measure::detail::staff
