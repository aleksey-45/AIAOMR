#pragma once

// staff 侧滑音斜线：与 connector（tie/slur 弧）分开扫描。输入是去谱线/符干/梁/尾后的墨图；
// 只输出贴住至少一个符头的斜线段，不猜方向/时值。

#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

// 滑线直线性用 90 分位垂距（抗笔画端部 1–2px 毛刺/临时记号残边）；pair/单侧两条路径共用。
// 实测 v4 deg≈24：直滑线/被 ♯ 打断的残段 p90≈1.8–2.1px，浅弧顶片段 p90≈3.6px。
inline constexpr double kSlideResidualPercentileRatio = 0.90;

// 一个通过直线形态闸的滑线候选（裁片像素坐标，points 左→右）。
struct SlideLineSegment {
    common::Rect box;
    std::vector<common::PointF> points;
    double residual{0.0};
};

// 从二值图 mask 的 8 连通域里找细直线候选：尺寸/填充率/厚度/角度门 + 90 分位残差。
// offset_x/offset_y 把相对 mask 的像素坐标平移到裁片坐标；pair ROI 与单侧整格共用。
std::vector<SlideLineSegment> fit_slide_lines(const cv::Mat& mask, int offset_x, int offset_y,
                                              double deg,
                                              const StaffSymbolOptions::Slides& options);

// 共线残段合并：同一直线、间隔 <= merge_gap_deg 的候选拼成一条；pair ROI 与单侧整格共用。
void merge_collinear_slide_lines(std::vector<SlideLineSegment>& segments, double deg,
                                 const StaffSymbolOptions::Slides& options);

void detect_staff_slides(const cv::Mat& ink, double deg, const std::vector<float>& staff_lines,
                         const std::vector<NoteHead>& heads, const std::vector<Stem>& stems,
                         const std::vector<BeamMark>& beams, const std::vector<FlagMark>& flags,
                         const StaffSymbolOptions::Slides& options, std::vector<StaffSlide>& out,
                         const std::vector<Accidental>& accidentals = {});

// 符头对引导的滑线候选：在已抹掉谱线/符干/梁/尾/符头/临时记号框的 pair_clean 上，按符头对
// ROI 拟合细直线并贴两端符头（单侧/自配斜线留给 detect_staff_slides 的单侧路径）。
void detect_pair_slides(const cv::Mat& pair_clean, double deg, const std::vector<NoteHead>& heads,
                        const StaffSymbolOptions::Slides& options,
                        const std::vector<Accidental>& accidentals, std::vector<StaffSlide>& out);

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
