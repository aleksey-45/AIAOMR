#pragma once

// BLSME 谱号/临时记号原型库（T01，2026-12-23）：9 个统计原型，K = 2/2/1/2/2。
// 数据在 clef_acc_template_data.inc（由 BLSME 字体推导，无真实裁片、无运行时字体/Python）。
// 本头只提供只读查询与一个小解码助手；soft 加权 ZNCC / binary F1 匹配内核由 T02 的
// common 内核实现，本头不预设阈值。
// 物理尺寸：width_deg/height_deg 是 tight 字形的源 bbox 均值；渲染到目标 deg 时**等比缩放**
// （宽高共用同一 scale = deg * 0.5 * (width_deg/src.width + height_deg/src.height)，无边框），
// 不是逐轴拉伸。配方与全量 review 证据见 docs/reports/20261225_uniform_template_scaling.md。
// 二值画布：解码 alpha >= 0.5（等价于 nibble >= 8）。

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "aiaomr/common/glyph_template.hpp"
#include "aiaomr/common/glyph_templates/clef_acc_template_data.inc"

namespace aiaomr::common::glyph_templates {

using blsme::ClefAccPrototypeRecord;

inline constexpr int kClefAccPrototypeCount = blsme::kClefAccPrototypeCount;

// kind 顺序与 blsme::kClefAccKindBegin / kClefAccKindCount 对齐。
enum class ClefAccKind : int {
    kTrebleClef = 0,
    kBassClef = 1,
    kSharp = 2,
    kFlat = 3,
    kNatural = 4,
};

inline constexpr std::array<std::string_view, 5> kClefAccKindNames = {"treble_clef", "bass_clef",
                                                                      "sharp", "flat", "natural"};

inline constexpr int clef_acc_kind_begin(ClefAccKind kind) {
    return blsme::kClefAccKindBegin[static_cast<int>(kind)];
}

inline constexpr int clef_acc_kind_count(ClefAccKind kind) {
    return blsme::kClefAccKindCount[static_cast<int>(kind)];
}

// 每种 kind 的 0 号原型是 proposal（同时也可作 verifier）；k = 2/2/1/2/2。
inline constexpr int clef_acc_proposal_index(ClefAccKind kind) {
    return clef_acc_kind_begin(kind);
}

inline constexpr std::string_view clef_acc_kind_name(ClefAccKind kind) {
    return kClefAccKindNames[static_cast<std::size_t>(kind)];
}

inline constexpr const std::array<ClefAccPrototypeRecord, kClefAccPrototypeCount>&
clef_acc_prototypes() {
    return blsme::kClefAccPrototypes;
}

// 解码结果：soft alpha（0..1）与 0/1 二值画布，同宽高；proposal / verifier 与
// binary F1 / soft ZNCC 共用同一份数据。label 即 kind；id/kind_name/sources/proposal 等
// 元数据在 record 上。
struct DecodedClefAccGlyph {
    int width{0};
    int height{0};
    std::vector<float> alpha;
    std::vector<std::uint8_t> binary;
};

inline DecodedClefAccGlyph decode_clef_acc_prototype(const ClefAccPrototypeRecord& prototype) {
    DecodedClefAccGlyph decoded;
    decoded.width = prototype.glyph.width;
    decoded.height = prototype.glyph.height;
    decoded.alpha = decode_glyph_template(prototype.glyph);
    decoded.binary.resize(decoded.alpha.size());
    for (std::size_t index = 0; index < decoded.alpha.size(); ++index) {
        decoded.binary[index] = decoded.alpha[index] >= 0.5f ? 1 : 0;
    }
    return decoded;
}

} // namespace aiaomr::common::glyph_templates
