#pragma once

// measure/staff/beam：横梁检测分段实现共享的类型与内部符号。只在 beam/ 内使用，
// 只允许 src/measure/staff/ 内 include。

#include <array>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {
namespace beam {

struct YRun {
    int top{0};
    int bottom{0};
};

struct LayerColumn {
    int x{0};
    int top{0};
    int bottom{0};
    int thickness{0};
};

struct Band {
    int x0{0};
    int x1{0};
    int width{0};
    double a{0.0};
    double b{0.0};
    double vertical_thickness{0.0};
    double thickness{0.0}; // 垂直于梁的厚度
    double coverage{0.0};
    std::vector<LayerColumn> columns;
    std::vector<int> sources;
    std::vector<int> stems;
};

// M-79：按本页/本行实测 stem 宽与梁厚自适应阈值（不按 unit/文件名分支）。
// 每个阈值仍保留 1px AA 下限；P 清晰谱的梁厚/stem 宽度接近旧标定，行为自然不变。
struct BeamAdaptive {
    double thickness_min_px{0.0};
    double thickness_max_px{0.0};
    double stem_width_deg{0.0};
    double slope_tol{0.0};
    int min_width_px{2};
    double max_pair_gap_px{0.0};
    // M-79：env 开关下统计被拒阶段（只诊断，不改阈值）。
    int pairs_seen{0};
    int rej_pair_up{0};
    int rej_pair_gap{0};
    int rej_columns{0};
    int rej_width{0};
    int rej_thickness{0};
    // 过厚拒收的子计数：只有这类拒收可能是梁与谱线竖直相邻、谱线并入 run 所致。
    int rej_thickness_over{0};
    int rej_slope{0};
    int rej_ratio{0};
    int rej_assign_single{0};
    int rej_assign_multi{0};
    int layer_skipped_width{0};
    int layer_max_break{0};
    int stems_layers_sum{0};
    int band_layers_sum{0};
};

// 从 stem 自由端向符头沿 y 取暗段（最多 max_runs 段，默认 6）；direction=+1 向下、-1 向上。
// max_runs 随 options.max_layers 增大，保证深层梁层也能被扫到；默认 6 保持旧行为。
std::vector<YRun> dark_runs_y(const cv::Mat& binary, int x, int start_y, int direction,
                              int max_scan, int max_runs = 6);

// 梁带四角点（平行四边形的上下边按 half 竖直厚度展开）。
std::array<common::PointF, 4> band_quad(const Band& band);

// 按本页实测 stem 宽/梁厚/间距推导自适应阈值与诊断计数。
BeamAdaptive measure_beam_adaptive(const cv::Mat& binary, double deg,
                                   const std::vector<Stem>& stems,
                                   const StaffSymbolOptions::Beams& options);

// 由同层列拟合梁带并过厚度/斜率/覆盖率闸；columns 按 x 排序后使用。
bool build_band(std::vector<LayerColumn> columns, const cv::Mat& binary, double deg,
                const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
                double stem_width_deg, Band& out);

// 两音成组梁只有 2 个真实列时补中点列，再走 build_band 的同一套闸。
bool build_band_or_pair(std::vector<LayerColumn> columns, const cv::Mat& binary, double deg,
                        const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
                        double stem_width_deg, Band& out);

// 谱线污染救援：仅当 build_band_or_pair 因“过厚”拒收时，把与谱线同行的 run 两端像素
// 剥掉后重试一次。梁贴着谱线时谱线光栅会被算进厚度；已通过或其它原因拒收的 band 不变。
bool build_band_or_pair_staffline_retry(std::vector<LayerColumn> columns, const cv::Mat& binary,
                                        double deg, const StaffSymbolOptions::Beams& options,
                                        BeamAdaptive& adaptive, double stem_width_deg,
                                        const std::vector<float>& staff_lines, Band& out);

// 相邻同向 stem 自由端连线：沿斜线取各层列并切成梁带候选。staff_lines 只供谱线污染救援。
void scan_pair(const cv::Mat& binary, double deg, const std::vector<float>& staff_lines,
               const std::vector<Stem>& stems, int left, int right,
               const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
               std::vector<Band>& bands);

// 两条梁带在 x 重叠/邻近处 y 差在容差内即可合并。
bool same_band(const Band& left, const Band& right, int max_column_gap, double deg);

// 合并同一条梁的多段候选：按 x 排序后只与 x 相邻的已合并带尝试（从最右往左），
// 某次 build_band 被拒时继续尝试更左的相邻带；合并后重跑 build_band 的闸，拒因计数保留。
void merge_bands(std::vector<Band>& bands, const cv::Mat& binary, double deg,
                 const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive,
                 double stem_width_deg);

// 给每条梁带关联覆盖的 stem，并丢弃无 stem 的带。
void assign_stems(std::vector<Band>& bands, const std::vector<Stem>& stems,
                  const StaffSymbolOptions::Beams& options, BeamAdaptive& adaptive, double deg);

} // namespace beam
} // namespace aiaomr::measure::detail::staff
