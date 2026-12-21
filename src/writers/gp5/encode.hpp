#pragma once

// writers 内部：assemble::ScoreDocument -> GP5 字节流。布局见 docs/spec/gp5_format_notes.md。
// 只写 GP5 子集；不做校验（由 write_gp5 先校验）。

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::writers::detail {

common::Result<std::vector<std::uint8_t>> encode_gp5(const assemble::ScoreDocument& document);

}  // namespace aiaomr::writers::detail
