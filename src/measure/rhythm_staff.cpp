// 节奏几何公共部分：裁片几何（五线位/TAB 保护/搜索带）、行墨迹、组件合并。
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "internal/rhythm_raster.hpp"
#include "rhythm_internal.hpp"

namespace aiaomr::measure::detail {

namespace rt = rhythm;

StaffContext make_staff_context(const common::Image& image,
                                const std::vector<float>& staff_lines, float deg,
                                const MeasureContext& context, const ReadOptions& options) {
    StaffContext staff;
    staff.deg = static_cast<double>(deg);
    staff.width = image.width;
    staff.height = image.height;
    staff.ticks_per_beat = context.ticks_per_beat;
    staff.bar_ticks = context.ticks_per_beat * context.beats_per_measure;
    staff.lines.reserve(staff_lines.size());
    for (const float line : staff_lines) {
        staff.lines.push_back(static_cast<double>(line));
    }
    const double top = staff.lines.front();
    const double bottom = staff.lines.back();
    // 检测带下界只到谱表下方 3.5 格（符干/横梁够用），避免读进 TAB 带。
    const double stem_bottom = bottom + rt::kStemBelowPadDeg * staff.deg;
    const auto clamp_band = [&](double pad_top, double pad_bottom) {
        rt::Band band;
        band.y0 = std::max(0, static_cast<int>(std::floor(top - pad_top)));
        band.y1 =
            std::min(staff.height, static_cast<int>(std::ceil(bottom + pad_bottom)) + 1);
        return band;
    };
    staff.head_band =
        clamp_band(rt::kHeadBandPadDeg * staff.deg, rt::kHeadBandPadDeg * staff.deg);
    staff.rest_band = clamp_band(options.thresholds.rhythm.staff_band_pad_deg * staff.deg,
                                 options.thresholds.rhythm.staff_band_pad_deg * staff.deg);
    // 符干带：谱线上方 5.5 格到 TAB 上方（stem_bottom 已按 TAB 保护裁剪）。
    staff.stem_band.y0 =
        std::max(0, static_cast<int>(std::floor(top - rt::kStemBandPadDeg * staff.deg)));
    staff.stem_band.y1 = std::max(
        staff.stem_band.y0 + 1,
        std::min(staff.height, static_cast<int>(std::ceil(stem_bottom)) + 1));
    return staff;
}

bool row_ink_span_in(const rt::BinaryImage& binary, int y, int search_left, int search_right,
                     int& left, int& right) {
    if (y < 0 || y >= binary.height) {
        return false;
    }
    const int scan_left = std::max(0, search_left);
    const int scan_right = std::min(binary.width - 1, search_right);
    int column = -1;
    for (int x = scan_left; x <= scan_right; ++x) {
        if (binary.at(x, y) != 0) {
            column = x;
            break;
        }
    }
    if (column < 0) {
        return false;
    }
    left = column;
    while (left > 0 && binary.at(left - 1, y) != 0) {
        --left;
    }
    right = column;
    while (right + 1 < binary.width && binary.at(right + 1, y) != 0) {
        ++right;
    }
    return true;
}

bool row_ink_span(const rt::BinaryImage& binary, int y, int center_column, int& left,
                  int& right) {
    return row_ink_span_in(binary, y, center_column - 3, center_column + 3, left, right);
}

int contiguous_ink_width(const rt::BinaryImage& binary, int y, int center_column) {
    int left = 0;
    int right = 0;
    if (!row_ink_span(binary, y, center_column, left, right)) {
        return 0;
    }
    return right - left + 1;
}

bool row_is_staff_line(int y, const StaffContext& staff) {
    const int pad = px_of(rt::kStaffLineErasePadDeg, staff.deg);
    for (const double line : staff.lines) {
        if (std::abs(y - round_to_int(line)) <= pad) {
            return true;
        }
    }
    return false;
}

rhythm::Component merge_components(const rhythm::Component& first,
                                   const rhythm::Component& second) {
    rt::Component merged;
    merged.x0 = std::min(first.x0, second.x0);
    merged.y0 = std::min(first.y0, second.y0);
    merged.x1 = std::max(first.x1, second.x1);
    merged.y1 = std::max(first.y1, second.y1);
    merged.area = first.area + second.area;
    merged.mask.assign(static_cast<std::size_t>(merged.width()) *
                           static_cast<std::size_t>(merged.height()),
                       0);
    const auto blit = [&merged](const rt::Component& source) {
        for (int y = 0; y < source.height(); ++y) {
            for (int x = 0; x < source.width(); ++x) {
                if (source.at(source.x0 + x, source.y0 + y) == 0) {
                    continue;
                }
                merged.mask[static_cast<std::size_t>(source.y0 + y - merged.y0) *
                                static_cast<std::size_t>(merged.width()) +
                            static_cast<std::size_t>(source.x0 + x - merged.x0)] = 1;
            }
        }
    };
    blit(first);
    blit(second);
    return merged;
}

std::vector<rt::Component> merge_fragments(std::vector<rt::Component> components,
                                           double overlap_ratio, int gap_px, int max_width,
                                           int max_height) {
    bool merged_any = true;
    while (merged_any) {
        merged_any = false;
        for (std::size_t i = 0; i < components.size() && !merged_any; ++i) {
            for (std::size_t j = i + 1; j < components.size(); ++j) {
                const rt::Component& first = components[i];
                const rt::Component& second = components[j];
                if (rt::x_overlap_ratio(first, second) < overlap_ratio) {
                    continue;
                }
                const int gap =
                    std::max(first.y0, second.y0) - std::min(first.y1, second.y1) - 1;
                if (gap > gap_px) {
                    continue;
                }
                const int merged_width = std::max(first.x1, second.x1) -
                                         std::min(first.x0, second.x0) + 1;
                const int merged_height = std::max(first.y1, second.y1) -
                                          std::min(first.y0, second.y0) + 1;
                if ((max_width > 0 && merged_width > max_width) ||
                    (max_height > 0 && merged_height > max_height)) {
                    continue;
                }
                components[i] = merge_components(first, second);
                components.erase(components.begin() + static_cast<std::ptrdiff_t>(j));
                merged_any = true;
                break;
            }
        }
    }
    return components;
}

namespace {

int erased_rows_in(const Rect& box, const StaffContext& staff) {
    int count = 0;
    for (int y = box.y; y < box.y1(); ++y) {
        if (row_is_staff_line(y, staff)) {
            ++count;
        }
    }
    return count;
}

}  // namespace

double component_fill_in_box(const rt::Component& component, const Rect& box,
                             const StaffContext& staff) {
    int ink = 0;
    for (int y = box.y; y < box.y1(); ++y) {
        for (int x = box.x; x < box.x1(); ++x) {
            if (x < component.x0 || x > component.x1 || y < component.y0 || y > component.y1) {
                continue;
            }
            if (component.at(x, y) != 0) {
                ++ink;
            }
        }
    }
    // 擦线行在原图上有墨、在二值图里被抹掉了；算填充率时从分母扣掉这些行，
    // 否则坐在谱线上的实心符头会被低估成"空心"。
    const double effective_area =
        static_cast<double>(box.area()) -
        static_cast<double>(erased_rows_in(box, staff)) * static_cast<double>(box.width);
    if (effective_area <= 0.0) {
        return 0.0;
    }
    return static_cast<double>(ink) / effective_area;
}

double center_ink_fraction(const rt::Component& component, const Rect& box, double ratio,
                           const StaffContext& staff) {
    const int window_width = std::max(1, round_to_int(static_cast<double>(box.width) * ratio));
    const int window_height = std::max(1, round_to_int(static_cast<double>(box.height) * ratio));
    const int x0 = box.x + (box.width - window_width) / 2;
    const int y0 = box.y + (box.height - window_height) / 2;
    int ink = 0;
    for (int y = y0; y < y0 + window_height; ++y) {
        for (int x = x0; x < x0 + window_width; ++x) {
            if (x < component.x0 || x > component.x1 || y < component.y0 || y > component.y1) {
                continue;
            }
            if (component.at(x, y) != 0) {
                ++ink;
            }
        }
    }
    const Rect window{x0, y0, window_width, window_height};
    const double effective_area =
        static_cast<double>(window.area()) -
        static_cast<double>(erased_rows_in(window, staff)) *
            static_cast<double>(window_width);
    if (effective_area <= 0.0) {
        return 0.0;
    }
    return static_cast<double>(ink) / effective_area;
}

}  // namespace aiaomr::measure::detail
