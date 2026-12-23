#pragma once

// writers 内部：Gp5Projection -> GP5 字节流。布局见 docs/spec/gp5_format_notes.md。
// 只写 GP5 子集；不做校验（由 write_gp5 先校验并投影）。

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "project.hpp"

namespace aiaomr::writers::detail {

// header 提供曲级文本与 tempo（title/artist/tabber/tempo）；projection 提供轨/小节/音高。
common::Result<std::vector<std::uint8_t>> encode_gp5(const assemble::ScoreHeader& header,
                                                     const Gp5Projection& projection);

} // namespace aiaomr::writers::detail
