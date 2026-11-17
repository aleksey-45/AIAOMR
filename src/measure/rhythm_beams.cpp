// 横梁检测（R-16）：去符干/细笔画 → 找横向粗段 → 按符干自由端归属 → 按"梁线中心 y"
// 分层（同层碎片被谱线切开会自动聚回一层）。层数 = 八分/十六分/三十二分的层数。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure::detail {

namespace rt = rhythm;

namespace {

double median_stem_thickness(const std::vector<StemCandidate>& stems) {
    if (stems.empty()) {
        return 0.0;
    }
    std::vector<int> thicknesses;
    thicknesses.reserve(stems.size());
    for (const StemCandidate& stem : stems) {
        thicknesses.push_back(stem.thickness);
    }
    std::sort(thicknesses.begin(), thicknesses.end());
    return static_cast<double>(thicknesses[thicknesses.size() / 2]);
}

}  // namespace

double BeamSegment::center_at(double x) const {
    if (columns.empty()) {
        return 0.0;
    }
    if (x <= static_cast<double>(columns.front().first)) {
        return columns.front().second;
    }
    if (x >= static_cast<double>(columns.back().first)) {
        return columns.back().second;
    }
    for (std::size_t index = 1; index < columns.size(); ++index) {
        if (x <= static_cast<double>(columns[index].first)) {
            const auto& previous = columns[index - 1];
            const auto& current = columns[index];
            const double span = static_cast<double>(current.first - previous.first);
            if (span <= 0.0) {
                return current.second;
            }
            const double t = (x - static_cast<double>(previous.first)) / span;
            return previous.second + (current.second - previous.second) * t;
        }
    }
    return columns.back().second;
}

std::vector<BeamSegment> detect_beams(const rt::BinaryImage& no_lines,
                                      const StaffContext& staff,
                                      const std::vector<StemCandidate>& stems) {
    std::vector<BeamSegment> beams;
    const double page_median = median_stem_thickness(stems);
    const double median_thickness =
        page_median > 0.0 ? page_median : 0.14 * staff.deg;
    const int erase_limit = round_to_int(median_thickness) + px_of(rt::kBeamStemEraseDeg, staff.deg);

    // 梁比符干厚（旧 R-16 约 2-4.5 倍符干厚；本语料不同刻印 1.2-3 倍都有，取下限 1.2 倍）。
    const double min_thickness =
        std::max(rt::kBeamMinThicknessDeg * staff.deg, 1.2 * median_thickness);
    const double max_thickness =
        std::max(rt::kBeamMaxThicknessDeg * staff.deg, 4.5 * median_thickness);
    // 去符干/细笔画：逐行把横向短游程抹掉（梁比符干厚，长游程保留）。
    rt::BinaryImage mask = no_lines;
    for (int y = staff.stem_band.y0; y < staff.stem_band.y1; ++y) {
        for (const rt::Run& run : rt::row_runs(mask, y, 0, staff.width)) {
            if (run.width() <= erase_limit) {
                for (int x = run.x0; x <= run.x1; ++x) {
                    mask.set(x, y, 0);
                }
            }
        }
    }
    const double min_width = rt::kBeamMinWidthDeg * staff.deg;
    const double attach_tol = rt::kBeamAttachTolDeg * staff.deg;
    const double band = rt::kBeamBandDeg * staff.deg;
    std::vector<rt::Component> components = rt::connected_components(mask, staff.stem_band);
    for (const rt::Component& component : components) {
        if (component.area < 6) {
            continue;
        }
        const double width = static_cast<double>(component.width());
        if (width < min_width) {
            continue;
        }
        const double thickness = static_cast<double>(component.area) / width;
        if (thickness < min_thickness || thickness > max_thickness) {
            continue;
        }
        if (width / std::max(thickness, 1e-6) < rt::kBeamMinAspectRatio) {
            continue;
        }
        BeamSegment beam;
        beam.box = Rect{component.x0, component.y0, component.width(), component.height()};
        for (int x = component.x0; x <= component.x1; ++x) {
            int sum = 0;
            int count = 0;
            for (int y = component.y0; y <= component.y1; ++y) {
                if (component.at(x, y) != 0) {
                    sum += y;
                    ++count;
                }
            }
            if (count > 0) {
                beam.columns.emplace_back(x, static_cast<double>(sum) / count);
            }
        }
        if (beam.columns.size() < 2) {
            continue;
        }
        // 长斜梁 bbox 高，不能按高度筛；用中心线斜率上限把竖直笔画/弯钩挡在外面。
        const double x_span =
            static_cast<double>(beam.columns.back().first - beam.columns.front().first);
        if (x_span > 0.0) {
            const double slope = (beam.columns.back().second - beam.columns.front().second) /
                                 x_span;
            if (std::abs(slope) > rt::kBeamMaxSlope) {
                continue;
            }
        }
        // 梁必须接到符干上（符干自由端）；孤立粗段（休止字形/印刷数字/歌词横线）不是梁。
        bool attached = false;
        for (const StemCandidate& stem : stems) {
            if (stem.x < static_cast<double>(beam.box.x) - attach_tol ||
                stem.x > static_cast<double>(beam.box.x1()) + attach_tol) {
                continue;
            }
            if (!stem.direction_known) {
                attached = true;   // 方向未定的（符头被裁）交给分层阶段判断
                break;
            }
            const double free = stem.direction_up ? static_cast<double>(stem.top)
                                                  : static_cast<double>(stem.bottom);
            if (std::abs(beam.center_at(stem.x) - free) <= band) {
                attached = true;
                break;
            }
        }
        if (!attached) {
            continue;
        }
        beams.push_back(std::move(beam));
    }
    std::sort(beams.begin(), beams.end(), [](const BeamSegment& left, const BeamSegment& right) {
        if (left.box.x != right.box.x) {
            return left.box.x < right.box.x;
        }
        return left.box.y < right.box.y;
    });
    return beams;
}

void assign_beam_layers(std::vector<StemCandidate>& stems,
                        const std::vector<BeamSegment>& beams, const StaffContext& staff) {
    const double attach_tol = rt::kBeamAttachTolDeg * staff.deg;
    const double layer_tolerance = rt::kBeamLayerSepDeg * staff.deg;
    const double band = rt::kBeamBandDeg * staff.deg;
    const double outside_pad = rt::kBeamOutsidePadDeg * staff.deg;
    for (StemCandidate& stem : stems) {
        if (!stem.direction_known) {
            // 符头被裁片切掉时用端点贴搜索带边缘推断方向：干顶贴带上沿 -> 符头在上 -> 干朝下。
            if (static_cast<double>(stem.raw_top) <=
                static_cast<double>(staff.stem_band.y0) + rt::kStemEdgeClipDeg * staff.deg) {
                stem.direction_up = false;
                stem.direction_known = true;
            } else if (static_cast<double>(stem.raw_bottom) >=
                       static_cast<double>(staff.stem_band.y1) -
                           rt::kStemEdgeClipDeg * staff.deg) {
                stem.direction_up = true;
                stem.direction_known = true;
            } else {
                continue;
            }
        }
        const double free_y = stem.direction_up ? static_cast<double>(stem.top)
                                                : static_cast<double>(stem.bottom);
        std::vector<double> centers;
        for (const BeamSegment& beam : beams) {
            if (stem.x < static_cast<double>(beam.box.x) - attach_tol ||
                stem.x > static_cast<double>(beam.box.x1()) + attach_tol) {
                continue;
            }
            const double center = beam.center_at(stem.x);
            if (std::abs(center - free_y) > band) {
                continue;
            }
            const bool outside = stem.direction_up ? center <= free_y + outside_pad
                                                   : center >= free_y - outside_pad;
            if (!outside) {
                continue;
            }
            centers.push_back(center);
        }
        if (centers.empty()) {
            continue;
        }
        std::sort(centers.begin(), centers.end());
        int layers = 1;
        double last_center = centers.front();
        for (std::size_t index = 1; index < centers.size(); ++index) {
            if (centers[index] - last_center > layer_tolerance) {
                ++layers;
                last_center = centers[index];
            }
        }
        stem.beam_layers = std::min(layers, rt::kBeamMaxLayers);
        stem.beamed = stem.beam_layers > 0;
    }
}

}  // namespace aiaomr::measure::detail
