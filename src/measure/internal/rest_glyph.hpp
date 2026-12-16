#pragma once

// 八分休止的真实字形模板（deg=17 基础尺寸）；临时记号候选用它排除与休止字形相近的 ♭。
// 数据与访问器实现在 staff.rest（模板数据路径/行号由 C4 registry 引用）；声明显式共享给 marks。

namespace aiaomr::measure::detail::rest {

struct RestGlyphTemplate {
    int width{0};
    int height{0};
    const char* const* rows{nullptr};
};

const RestGlyphTemplate& eighth_rest_glyph();

} // namespace aiaomr::measure::detail::rest
