#pragma once

#include <span>

#include "aiaomr/common/glyph_match/glyph_match.hpp"
#include "aiaomr/measure/api.hpp"

// BLSME 休止原型：初筛每类 1 个 proposal（bank[0]），候选再对同类 2–3 个原型复核。
// 数据与访问器实现在 staff.rest（模板数据路径/行号由 C4 registry 引用）；声明显式共享给 marks。

namespace aiaomr::measure::detail::rest {

struct RestGlyphTemplate {
    int width{0};
    int height{0};
    const char* const* rows{nullptr};
};

// 每类：[0]=proposal（初筛唯一模板），全部项=复核原型；无原型类型返回空 span。
std::span<const RestGlyphTemplate> rest_prototypes(RestKind kind);

// marks/accidental_scan 兼容：eighth proposal（rest_prototypes(RestKind::kEighth)[0]）。
const RestGlyphTemplate& eighth_rest_glyph();

// deg 锁定尺度的 eighth proposal，供 marks/accidental_scan 做 ♭-vs-rest 比较（不再按框拉伸）。
const common::glyph_match::BinaryTemplate& eighth_rest_template_for_deg(double deg);

} // namespace aiaomr::measure::detail::rest
