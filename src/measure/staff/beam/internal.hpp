#pragma once

// measure/staff 横梁内部共享类型：带/列/参数与层计数入口。只允许 beam/ 内 include。

#include <array>
#include <vector>

#include <opencv2/core.hpp>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"

namespace aiaomr::measure::detail::staff {

struct Column {
    int x{0};
    int top{0};
    int bottom{0};
    int thickness{0};
};

struct Band {
    int x0{0};
    int x1{0};
    double a{0.0};
    double b{0.0};
    double vertical_thickness{0.0};
    double thickness{0.0};
    double coverage{0.0};
    std::vector<Column> columns;
    std::vector<int> sources;
    std::vector<int> stems;

    int width() const {
        return x1 - x0 + 1;
    }
};

struct Params {
    double deg{0.0};
    int max_layers{0};
    int max_runs{6};
    int max_scan_px{0};
    int lead_px{0};
    double max_layer_gap_px{0.0};
    int max_column_gap_px{2};
    double min_pair_gap_px{1.0};
    double max_pair_gap_px{0.0};
    double min_thickness_deg{0.0};
    double max_thickness_deg{0.0};
    int min_width_px{2};
    int first_layer_width_px{0};
    int min_layer_width_px{0};
    double slope_tol{0.0};
    double thickness_min_px{0.0};
    double thickness_max_px{0.0};
    double thickness_min_ratio{0.0};
    double thickness_layer_tolerance{0.0};
    double attach_tol_px{0.0};
    double attach_band_px{0.0};
    double orphan_tol_px{0.0};
    double min_ink_coverage{0.0};
    double stem_width_deg{0.0};
    // 贴谱线细 run 门（T35）：判线容差（deg）与细 run 厚度比例（×thickness_min；1.0=原行为）。
    double on_staff_line_tol_deg{0.0};
    double on_staff_line_thin_ratio{0.0};
    // 行内谱线 y（row-local）：识别贴着梁的细 run 是谱线而不是梁层。
    std::vector<float> staff_lines;
};

inline std::array<common::PointF, 4> band_quad(const Band& band) {
    const double half = 0.5 * band.vertical_thickness;
    const double y0 = band.a * static_cast<double>(band.x0) + band.b;
    const double y1 = band.a * static_cast<double>(band.x1) + band.b;
    return {
        common::PointF{static_cast<float>(band.x0), static_cast<float>(y0 - half)},
        common::PointF{static_cast<float>(band.x1), static_cast<float>(y1 - half)},
        common::PointF{static_cast<float>(band.x1), static_cast<float>(y1 + half)},
        common::PointF{static_cast<float>(band.x0), static_cast<float>(y0 + half)},
    };
}

// scan.cpp: 灰度剖面数单列墨峰；layers.cpp: 按 x/y 认领 stem。
int profile_at(const cv::Mat& ink, const Band& band, double x);
void assign_stems(std::vector<Band>& bands, const std::vector<Stem>& stems, const Params& p);

// 由 layers.cpp 实现：按 stem 认领的带计算层数，写回 stems.beam_layers，并产出 BeamMark。
void assign_layers_and_collect(std::vector<Band>& bands, std::vector<Stem>& stems,
                               const cv::Mat& ink_float, const Params& p,
                               std::vector<BeamMark>& beams);

} // namespace aiaomr::measure::detail::staff
