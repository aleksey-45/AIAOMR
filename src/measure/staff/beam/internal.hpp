#pragma once

// measure/staff/beam：横梁检测分段实现共享的类型与内部符号。只在 beam/ 内使用，
// 只允许 src/measure/staff/ 内 include。

#include <array>
#include <cstdio>
#include <cstdlib>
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

// M-79：按本页/本行实测 stem 宽与梁厚自适应阈值（不按 unit/文件名分支）；每个阈值仍保留
// 1px AA 下限，P 清晰谱接近旧标定。由 measure_beam_adaptive 产出后只读，不再承载诊断计数。
struct BeamThresholds {
    double thickness_min_px{0.0};
    double thickness_max_px{0.0};
    double stem_width_deg{0.0};
    double slope_tol{0.0};
    int min_width_px{2};
    double max_pair_gap_px{0.0};
};

// M-79：env 开关下统计被拒阶段（只诊断，不改阈值、不参与判定）。
struct BeamDiagnostics {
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

// 一次检测共享的只读输入、实测阈值与可变诊断计数；各阶段传它，避免 6–8 个参数。
struct BeamContext {
    const cv::Mat& binary;
    const cv::Mat& ink_float;
    double deg{0.0};
    const std::vector<float>& staff_lines;
    std::vector<Stem>& stems;
    const StaffSymbolOptions::Beams& options;
    BeamThresholds thresholds;
    BeamDiagnostics diag;
};

// 所有 AIAOMR_DEBUG_BEAM 输出集中经这里（唯一 getenv 点）；未开启时直接返回。
inline bool debug_enabled() {
    return std::getenv("AIAOMR_DEBUG_BEAM") != nullptr;
}

template <typename... Args> inline void debug_log(const char* format, Args... args) {
    if (debug_enabled()) {
        std::fprintf(stderr, format, args...);
    }
}

// 梁带四角点（平行四边形的上下边按 half 竖直厚度展开）。
std::array<common::PointF, 4> band_quad(const Band& band);

// 按本页实测 stem 宽/梁厚/间距推导自适应阈值（不含诊断计数）。
BeamThresholds measure_beam_adaptive(const cv::Mat& binary, double deg,
                                     const std::vector<Stem>& stems,
                                     const StaffSymbolOptions::Beams& options);

// 成对候选完整放行路径：两音只有 2 个真实列时补中点、走无副作用 build_band 的全部闸；
// 仅“过厚”被拒且谱线可测时剥掉谱线行重试一次。拒因计数在此累计；成功返回 true 并写 out。
bool build_pair_band(std::vector<LayerColumn> columns, BeamContext& ctx, double stem_width_deg,
                     Band& out);

// 相邻同向 stem 自由端连线：沿斜线取各层列并切成梁带候选。
void scan_pair(BeamContext& ctx, int left, int right, std::vector<Band>& bands);

// 合并同一条梁的多段候选：按 x 排序后只与 x 相邻的已合并带从右往左试；某次 build 被拒
// 继续试更左的相邻带，合并后重跑同一套闸，拒因计数保留。
void merge_bands(std::vector<Band>& bands, BeamContext& ctx);

// 给每条梁带关联覆盖的 stem，并丢弃无 stem 的带。
void assign_stems(std::vector<Band>& bands, BeamContext& ctx);

} // namespace beam
} // namespace aiaomr::measure::detail::staff
