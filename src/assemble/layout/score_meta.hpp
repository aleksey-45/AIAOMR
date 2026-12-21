#pragma once

// assemble/layout 内部：skeleton 全局元数据到显示格的有效值传播（单源）。

#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::assemble::detail {

// 有效调号：meta.key 缺省 C/1；key_changes 按 measure 升序推进，忽略 measure<=0，
// 遇 measure>display_index 停。小节头调号与音高上下文共用这一份传播结果。
skeleton::KeySignature effective_key(const skeleton::ScoreMeta& meta, int display_index);

// 有效谱号：meta.clef 起，clef_changes 中 measure>0 且 measure<=display_index 的最后一条生效。
// rhythm 的音高换算与 assemble 的 Measure.clef 共用这一份传播结果。
skeleton::Clef effective_clef(const skeleton::ScoreMeta& meta, int display_index);

} // namespace aiaomr::assemble::detail
