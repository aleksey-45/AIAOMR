#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

#include "../staff_common.hpp"

namespace aiaomr::measure::detail::staff {
namespace {

int gray_profile_layers(const cv::Mat& ink, const Band& band, const std::vector<Stem>& stems,
                        double deg) {
    if (ink.empty() || band.width() <= 0) {
        return 0;
    }
    int best = 0;
    for (const double fraction : {0.5, 0.3, 0.7, 0.15, 0.85}) {
        const double x = static_cast<double>(band.x0) + fraction * band.width();
        bool near_stem = false;
        for (const int index : band.stems) {
            if (index >= 0 && static_cast<std::size_t>(index) < stems.size() &&
                std::abs(static_cast<double>(stems[static_cast<std::size_t>(index)].x) - x) <=
                    0.25 * deg) {
                near_stem = true;
                break;
            }
        }
        if (near_stem) {
            continue;
        }
        best = std::max(best, profile_at(ink, band, x));
    }
    return best;
}
} // namespace

void assign_stems(std::vector<Band>& bands, const std::vector<Stem>& stems, const Params& p) {
    for (Band& band : bands) {
        for (std::size_t index = 0; index < stems.size(); ++index) {
            const Stem& stem = stems[index];
            const bool source = std::find(band.sources.begin(), band.sources.end(),
                                          static_cast<int>(index)) != band.sources.end();
            const double x_tol =
                source ? std::max(p.attach_tol_px, p.orphan_tol_px) : p.attach_tol_px;
            if (stem.x < static_cast<double>(band.x0) - x_tol ||
                stem.x > static_cast<double>(band.x1) + x_tol) {
                continue;
            }
            const double free_y = static_cast<double>(stem.up ? stem.y_top : stem.y_bottom);
            if (source || std::abs(free_y - (band.a * static_cast<double>(stem.x) + band.b)) <=
                              p.attach_band_px) {
                band.stems.push_back(static_cast<int>(index));
            }
        }
        if (band.stems.empty()) {
            for (const int source : band.sources) {
                if (source < 0 || source >= static_cast<int>(stems.size())) {
                    continue;
                }
                const Stem& stem = stems[static_cast<std::size_t>(source)];
                if (stem.x >= static_cast<double>(band.x0) - p.orphan_tol_px &&
                    stem.x <= static_cast<double>(band.x1) + p.orphan_tol_px) {
                    band.stems.push_back(source);
                }
            }
        }
    }
    bands.erase(std::remove_if(bands.begin(), bands.end(),
                               [](const Band& band) { return band.stems.empty(); }),
                bands.end());
}

void assign_layers_and_collect(std::vector<Band>& bands, std::vector<Stem>& stems,
                               const cv::Mat& ink_float, const Params& p,
                               std::vector<BeamMark>& beams) {
    std::vector<int> band_layer(bands.size(), 0);
    for (std::size_t index = 0; index < stems.size(); ++index) {
        Stem& stem = stems[index];
        const double free_y = static_cast<double>(stem.up ? stem.y_top : stem.y_bottom);
        std::vector<std::pair<double, std::size_t>> assigned;
        std::vector<double> thicknesses;
        int profile_layers = 0;
        for (std::size_t band_index = 0; band_index < bands.size(); ++band_index) {
            const Band& band = bands[band_index];
            if (std::find(band.stems.begin(), band.stems.end(), static_cast<int>(index)) ==
                band.stems.end()) {
                continue;
            }
            assigned.emplace_back(
                std::abs(free_y - (band.a * static_cast<double>(stem.x) + band.b)), band_index);
            thicknesses.push_back(band.thickness);
            profile_layers =
                std::max(profile_layers, gray_profile_layers(ink_float, band, stems, p.deg));
        }
        if (assigned.empty()) {
            continue;
        }
        std::sort(assigned.begin(), assigned.end());
        const double median_thickness = median(thicknesses);
        int layers = 0;
        bool unknown = false;
        for (const auto& entry : assigned) {
            const Band& band = bands[entry.second];
            if (median_thickness > 0.0 && std::abs(band.thickness - median_thickness) >
                                              p.thickness_layer_tolerance * median_thickness) {
                continue;
            }
            const int width_limit = layers == 0 ? p.first_layer_width_px : p.min_layer_width_px;
            if (band.width() < width_limit) {
                if (layers == 0) {
                    unknown = true;
                }
                continue;
            }
            ++layers;
            band_layer[entry.second] =
                band_layer[entry.second] == 0 ? layers : std::min(band_layer[entry.second], layers);
            if (layers > p.max_layers) {
                unknown = true;
                break;
            }
        }
        if (!unknown && profile_layers > layers) {
            layers = std::min(profile_layers, p.max_layers);
        }
        stem.beam_layers = unknown ? -1 : layers;
    }

    for (std::size_t band_index = 0; band_index < bands.size(); ++band_index) {
        const Band& band = bands[band_index];
        if (band.stems.empty()) {
            continue;
        }
        BeamMark mark;
        mark.quad = band_quad(band);
        mark.layer = band_layer[band_index] > 0 ? band_layer[band_index] : 1;
        mark.stems = band.stems;
        std::sort(mark.stems.begin(), mark.stems.end());
        beams.push_back(std::move(mark));
    }
    std::sort(beams.begin(), beams.end(), [](const BeamMark& left, const BeamMark& right) {
        return std::tie(left.quad[0].x, left.quad[0].y) <
               std::tie(right.quad[0].x, right.quad[0].y);
    });
}

} // namespace aiaomr::measure::detail::staff
