#pragma once

// 五线谱 tie/slur 连音弧检测（M3c）：去谱线 + 抹掉 stem/beam/flag 框 → 在相邻符头对之间找
// 细弧连通块 → 几何闸（跨度/高度/厚度/填充率/bow）→ 两端关联符头 → 同音高 tie / 异音高 slur。
// v1 只输出两端都关联到符头的弧；跨小节弧在裁片边缘被切断的不输出（等后续任务接）。
// 坐标：裁片像素；长度阈值以五线间距 deg 为单位。内部头，只允许 src/measure/ 内 include。

#include <cstdint>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 同音高 -> "tie"（line_index 相同且 >=0、space_index 相同且 >=0、或 |cy 差| <= 0.3deg），
// 否则 "slur"。分类只看几何，不猜音名；-1 是线上/间内哨兵，不参与同线/同间比较。
const char* connector_kind(const NoteHead& left, const NoteHead& right, double deg);

// 在整格 binary ink（width x height，非零=墨）上检测连音弧并追加到 out。
// 内部先去掉纯谱线像素，再抹掉 stems/beams/flags 的框（各外扩 1px）；一个符头对最多一条弧。
// 结果按 (from_head, to_head) 升序，确定性；不做 IO。
void detect_connectors(const std::vector<uint8_t>& ink, int width, int height, double deg,
                       const std::vector<float>& staff_lines,
                       const std::vector<NoteHead>& heads, const std::vector<Stem>& stems,
                       const std::vector<BeamMark>& beams, const std::vector<FlagMark>& flags,
                       const StaffSymbolOptions::Connectors& options,
                       std::vector<ConnectorMark>& out);

}  // namespace aiaomr::measure::detail::staff
