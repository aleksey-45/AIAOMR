#pragma once

// 五线谱 tie/slur 连音弧检测：候选优先。整格一次连通域，每个细弧连通块只 profile 一次，
// 再用端点查附近符头（x 索引），不按符头对切 ROI。同音高相邻 tie / 其余 slur。
// 坐标：裁片像素；长度阈值以五线间距 deg 为单位。内部头，只允许 src/measure/ 内 include。

#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 同音高且相邻 -> "tie"（line_index 相同且 >=0、space_index 相同且 >=0、或 |cy 差| <= 0.3deg），
// 否则 "slur"。分类只看几何，不猜音名；-1 是线上/间内哨兵，不参与同线/同间比较。
// adjacent=false（两端之间还有别的符头）时一定是多音弧：同音高也只是端点同音高，
// 可能是跨多音的 slur 或 legato 滑音弧，不能当 tie（tie 只连相邻的同音高音）。
const char* connector_kind(const NoteHead& left, const NoteHead& right, double deg,
                           bool adjacent = true);

// arc_ink：已去谱线、抹掉 stems/beams/flags 框、跨 stem 桥接、擦掉 pair 滑线与临时记号的
// 整格墨图（CV_8UC1，非零=墨）。按值接收可丢弃的工作副本，并在原地抹掉符头框（调用方不再
// 需要原图时传 std::move，省一次整帧 clone；需保留请传 clone()）；然后一次连通域 + 每候选
// 一次 profile；端点附近符头用 x 索引局部查询。结果按 (from_head, to_head) 升序，确定性；不做 IO。
void detect_connectors(cv::Mat arc_ink, double deg, const std::vector<NoteHead>& heads,
                       const StaffSymbolOptions::Connectors& options,
                       std::vector<ConnectorMark>& out);

} // namespace aiaomr::measure::detail::staff
