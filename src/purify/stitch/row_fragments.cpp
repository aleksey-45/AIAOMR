#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "row_assembler.hpp"
#include "row_model.hpp"

namespace aiaomr::purify::detail {
namespace {

std::string observation_id_text(std::size_t frame, std::size_t band, std::uint32_t content_hash) {
    return "f" + std::to_string(frame) + "b" + std::to_string(band) + "-" + hex8(content_hash);
}

// 线块竖线 x：行区间内“整列都墨”的窄列（按连续列聚成线，宽度 >6 的粗块不算小节线）。
std::vector<int> block_barline_xs(const GrayImage& gray, int y0, int y1) {
    std::vector<int> centers;
    const int begin = std::max(0, y0);
    const int end = std::min(y1, gray.height);
    if (gray.width <= 0 || end - begin < 8) {
        return centers;
    }
    std::vector<int> columns;
    for (int x = 0; x < gray.width; ++x) {
        int dark = 0;
        for (int y = begin; y < end; ++y) {
            dark += gray.at(x, y) < 170 ? 1 : 0;
        }
        if (dark * 100 >= (end - begin) * 85) {
            columns.push_back(x);
        }
    }
    for (std::size_t index = 0; index < columns.size();) {
        std::size_t run_end = index;
        while (run_end + 1 < columns.size() && columns[run_end + 1] == columns[run_end] + 1) {
            ++run_end;
        }
        const int width = columns[run_end] - columns[index] + 1;
        if (width <= 6) {
            centers.push_back((columns[index] + columns[run_end]) / 2);
        }
        index = run_end + 1;
    }
    return centers;
}
} // namespace

// FNV-1a：observation 内容 hash（只作为稳定 ID 的一部分，不参与任何判定）。
std::uint32_t content_hash_bytes(const std::vector<uint8_t>& bytes) {
    std::uint32_t hash = 2166136261u;
    for (const uint8_t value : bytes) {
        hash ^= value;
        hash *= 16777619u;
    }
    return hash;
}

std::string hex8(std::uint32_t value) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text(8, '0');
    for (int index = 7; index >= 0; --index) {
        text[static_cast<std::size_t>(index)] = kDigits[value & 0xFu];
        value >>= 4;
    }
    return text;
}

// 号行是否存在：按“号行条墨迹率”判定（结构证据，噪声不因单点墨迹放行）。
// 号行条高度用行数（deg）归一，阈值是面积比而不是绝对像素数。
bool number_row_strip_ink_present(const GrayImage& sample, int strip_rows, long ink) {
    if (strip_rows <= 0 || sample.width <= 0 || ink < 4) {
        return false;
    }
    const double area = static_cast<double>(sample.width) * static_cast<double>(strip_rows);
    constexpr double kMinNumberRowInkRate = 0.002;
    return static_cast<double>(ink) >= kMinNumberRowInkRate * area;
}

// 带顶离帧顶太近 = 号行被切；门槛用 deg（线距）归一，不按固定 px。
bool number_row_not_clipped(const SystemBand& band, double staff_spacing) {
    const double glue = std::max(3.0, 0.35 * std::max(1.0, staff_spacing));
    return static_cast<double>(band.y0) > glue;
}

// 合并行的号行来自上帧：号行条 = 样本顶部 1/4（已有 top_ink 统计）。
bool merged_row_has_number_strip(const GrayImage& sample, int merged_height, long top_ink) {
    const int top_strip = std::max(8, merged_height / 4);
    return number_row_strip_ink_present(sample, top_strip, top_ink);
}

bool band_is_complete_row(const SystemBand& band) {
    return band.staff_lines >= kRowCompleteStaffLines && band.tab_lines >= kRowMinTabLines;
}

FragmentInfo RowAssembler::build_fragment(const RowRef& ref, FragmentInfo::Kind kind) {
    FragmentInfo info;
    info.frame = ref.frame;
    info.band = ref.band;
    info.kind = kind;
    const FrameBands& frame = frames[ref.frame];
    const SystemBand& band = frame.bands[ref.band];
    const GrayImage& sample = frame.samples[ref.band];
    info.staff_lines = band.staff_lines;
    info.tab_lines = band.tab_lines;
    info.has_staff = band.staff_lines >= 4 && !band.first_line_centers.empty();
    info.has_tab = band.tab_lines >= 2 && !band.second_line_centers.empty();
    if (info.has_staff) {
        const int staff_first = band.first_line_centers.front() - band.y0;
        int dark = 0;
        for (int y = 0; y < std::min(staff_first, sample.height); ++y) {
            const uint8_t* row = sample.pixels.data() + sample.index(0, y);
            for (int x = 0; x < sample.width; ++x) {
                dark += row[x] < 170 ? 1 : 0;
            }
        }
        info.number_ink = dark;
    }
    int dark = 0;
    for (const uint8_t value : sample.pixels) {
        dark += value < 170 ? 1 : 0;
    }
    info.ink_coverage = sample.pixels.empty()
                            ? 0.0
                            : static_cast<double>(dark) / static_cast<double>(sample.pixels.size());
    if (ref.frame < masks.size() && masks[ref.frame].width > 0 && masks[ref.frame].height > 0) {
        const Mask& mask = masks[ref.frame];
        long long hidden = 0;
        for (int y = std::max(0, band.y0); y < std::min(band.y1, mask.height); ++y) {
            for (int x = 0; x < mask.width; ++x) {
                hidden += mask.bits[static_cast<std::size_t>(mask.index(x, y))] != 0 ? 1 : 0;
            }
        }
        const long long area = static_cast<long long>(std::max(1, band.y1 - band.y0)) * mask.width;
        info.ui_ratio = std::min(1.0, static_cast<double>(hidden) / static_cast<double>(area));
    }
    const double staff_ratio = std::min(1.0, static_cast<double>(band.staff_lines) / 5.0);
    const double tab_ratio = std::min(1.0, static_cast<double>(band.tab_lines) /
                                               static_cast<double>(std::max(1, prior.tab_lines)));
    info.quality = std::clamp(0.45 + 0.25 * staff_ratio + 0.20 * tab_ratio +
                                  0.30 * info.ink_coverage - 0.40 * info.ui_ratio,
                              0.0, 1.0);
    // 竖线 x 用于覆盖证明（barline 序列是“同一行”的强证据）与候选打分。
    if (true) {
        const GrayImage& gray = ensure_gray(ref.frame);
        const int margin = std::max(2, static_cast<int>(std::lround(prior.staff_spacing * 0.2)));
        if (info.has_staff) {
            info.barline_xs =
                block_barline_xs(gray, band.first_line_centers.front() - margin,
                                 band.first_line_centers.back() +
                                     static_cast<int>(std::lround(prior.staff_spacing)) + margin);
        } else if (info.has_tab) {
            const std::vector<int> tab = drop_edge_centers(band.second_line_centers);
            if (!tab.empty()) {
                info.barline_xs = block_barline_xs(gray, tab.front() - margin, tab.back() + margin);
            }
        }
    }
    info.content_hash = content_hash_bytes(sample.pixels);
    info.observation_id = observation_id_text(info.frame, info.band, info.content_hash);
    return info;
}
} // namespace aiaomr::purify::detail
