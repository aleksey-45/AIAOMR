#pragma once

// staff 侧滑音斜线：与 connector（tie/slur 弧）分开扫描。整格抽一次直线候选，端点再贴符头；
// 不再按符头对切 ROI，也不再有 pair/single 两条检测路径。只输出贴住至少一个符头的斜线段，
// 不猜方向/时值；legato/shift 语义由 fuse_staff_slide_pairs 根据弧覆盖决定。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// ink：原始整格墨图（单侧端点沿墨迹延长用）；clean：已去谱线并抹掉 stem/beam/flag 框的图。
// 本函数抹掉符头框与临时记号框后，整格找一次细直线候选并合并共线残段；每条线按两端局部
// 符头候选决定 pair 或 single。结果按 (box.x, from_head, to_head) 升序，确定性。
void detect_staff_slides(const cv::Mat& ink, const cv::Mat& clean, double deg,
                         const std::vector<NoteHead>& heads,
                         const StaffSymbolOptions::Slides& options, std::vector<StaffSlide>& out,
                         const std::vector<Accidental>& accidentals = {});

// 融合 raw slides 与连音弧（在两者都检测完之后调用）：
//   - 一个弧墨迹只归一个 head 对；只有同一符头链上的 slide 线与弧才融合成 legato_slide；
//     弧跨度必须由连续的 slide pair 完整覆盖（允许一条弧覆盖 2–3 个相邻 slide，GP8 的
//     sl. 长弧常这样画），中间缺一条就不融合（跨多音的独立 slur 不因夹着 slide 变 sl.）。
//   - 有 slide 无弧（且两端都有 head、不同 head）→ shift_slide。
//   - 同音高相邻符头的 tie 弧优先，不参与融合；slide 线落在弧墨迹上视作 slide 误检，不融合。
//   - 成功融合的弧从 connectors 移除；slides 原样保留作原始证据。
// out 按 (from_head, to_head) 排序；歧义/重复候选记 warnings。
void fuse_staff_slide_pairs(std::vector<StaffSlide>& slides, const std::vector<NoteHead>& heads,
                            double deg, std::vector<ConnectorMark>& connectors,
                            std::vector<StaffSlidePair>& out, std::vector<Warning>& warnings);

} // namespace aiaomr::measure::detail::staff
