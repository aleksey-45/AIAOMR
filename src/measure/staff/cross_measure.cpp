#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include <opencv2/core.hpp>

#include "../internal.hpp"
#include "../internal/image.hpp"
#include "staff_common.hpp"
#include "marks/connector_scan.hpp"
#include "marks/mark_ink.hpp"

// 跨小节 tie/slur：逐格读图看不到边界另一侧的符头。这里把同一系统内左右相邻两格的
// staff 图横向拼回一张，补跑一次 connector scan；只保留左右两端分属两格的弧，并挂到
// 右格（tie 的语义落在后一个音，挂右格才能按 cell 对齐 truth）。
// 不拼接 TAB、不触碰小节的裁片坐标；输出坐标相对右格 staff 图。

namespace aiaomr::measure {
namespace {

// 跨两格补检的弧跨度上限 = 单格 max_span_deg 的 2 倍（弧可横跨两格，单格上限只管一格）。
constexpr double kCrossSpanFactorRatio = 2.0;
constexpr int kAdjacencyTolPx = 2;       // 相邻格左右边界允许的像素重叠/间隙下限
constexpr double kAdjacencyTolDeg = 1.2; // 像素间隙上限（deg）；skeleton 的 measure box 间有栏距
constexpr double kMaxLineShiftDeg = 4.0; // 谱线纵向错位上限（deg）

using BeamMark = aiaomr::measure::BeamMark;
using ConnectorMark = aiaomr::measure::ConnectorMark;
using FlagMark = aiaomr::measure::FlagMark;
using NoteHead = aiaomr::measure::NoteHead;
using Stem = aiaomr::measure::Stem;

common::Image concat_staff(const common::Image& left, const common::Image& right, int dy,
                           int* right_top) {
    if (left.empty() || right.empty() || left.channels != right.channels) {
        return {};
    }
    const int top_pad = std::max(0, -dy);
    const int right_top_value = top_pad + dy;
    *right_top = right_top_value;
    common::Image out;
    out.width = left.width + right.width;
    out.height = std::max(left.height + top_pad, right_top_value + right.height);
    out.channels = left.channels;
    out.pixels.assign(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) *
                          static_cast<std::size_t>(out.channels),
                      255);
    const std::size_t dst_stride =
        static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.channels);
    const std::size_t left_stride =
        static_cast<std::size_t>(left.width) * static_cast<std::size_t>(left.channels);
    const std::size_t right_stride =
        static_cast<std::size_t>(right.width) * static_cast<std::size_t>(right.channels);
    const int left_top = top_pad;
    for (int y = 0; y < left.height; ++y) {
        std::memcpy(out.pixels.data() + static_cast<std::size_t>(left_top + y) * dst_stride,
                    left.pixels.data() + static_cast<std::size_t>(y) * left_stride, left_stride);
    }
    for (int y = 0; y < right.height; ++y) {
        std::memcpy(out.pixels.data() + static_cast<std::size_t>(right_top_value + y) * dst_stride +
                        left_stride,
                    right.pixels.data() + static_cast<std::size_t>(y) * right_stride, right_stride);
    }
    return out;
}

common::Rect shift_rect(const common::Rect& box, int dx, int dy = 0) {
    return common::Rect{box.x + dx, box.y + dy, box.width, box.height};
}

void append_shifted_heads(const std::vector<NoteHead>& source, int dx, int dy,
                          std::vector<NoteHead>* out) {
    for (const NoteHead& head : source) {
        NoteHead copy = head;
        copy.cx += static_cast<float>(dx);
        copy.cy += static_cast<float>(dy);
        copy.box = shift_rect(head.box, dx, dy);
        out->push_back(std::move(copy));
    }
}

void append_shifted_stems(const std::vector<Stem>& source, int dx, int dy, std::vector<Stem>* out) {
    for (const Stem& stem : source) {
        Stem copy = stem;
        copy.x += static_cast<float>(dx);
        copy.y_top += static_cast<float>(dy);
        copy.y_bottom += static_cast<float>(dy);
        copy.box = shift_rect(stem.box, dx, dy);
        out->push_back(std::move(copy));
    }
}

void append_shifted_beams(const std::vector<BeamMark>& source, int dx, int dy,
                          std::vector<BeamMark>* out) {
    for (const BeamMark& beam : source) {
        BeamMark copy = beam;
        for (common::PointF& point : copy.quad) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
        out->push_back(std::move(copy));
    }
}

void append_shifted_flags(const std::vector<FlagMark>& source, int dx, int dy,
                          std::vector<FlagMark>* out) {
    for (const FlagMark& flag : source) {
        FlagMark copy = flag;
        copy.box = shift_rect(flag.box, dx, dy);
        for (common::PointF& point : copy.centerline) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
        out->push_back(std::move(copy));
    }
}

bool adjacent(const skeleton::MeasureInput& left, const skeleton::MeasureNeighbor& neighbor) {
    // A12-2：相邻对几何由调用方显式投影传入；left.deg 只用于换算容差。
    if (!neighbor.same_system) {
        return false;
    }
    if (neighbor.overlap_px < neighbor.min_height_px / 2) {
        return false;
    }
    const double deg = left.deg > 0.0 ? left.deg : 20.0;
    const int max_gap =
        std::max(kAdjacencyTolPx, static_cast<int>(std::lround(kAdjacencyTolDeg * deg)));
    return neighbor.gap_px <= max_gap && neighbor.gap_px >= -kAdjacencyTolPx;
}

bool crosses_boundary(const ConnectorMark& connector, std::size_t left_heads) {
    if (connector.from_head < 0 || connector.to_head < 0) {
        return false;
    }
    const bool from_left = static_cast<std::size_t>(connector.from_head) < left_heads;
    const bool to_left = static_cast<std::size_t>(connector.to_head) < left_heads;
    return from_left != to_left;
}

// 单个相邻对补检：返回需追加到右格 connectors 的跨格弧（保持原候选顺序，含串行去重口径）。
// 只读 symbols；去重基线是右格已有 connectors（并行阶段只读），本对已接受的弧按序追加判断。
std::vector<ConnectorMark>
cross_pair_connectors(std::size_t index, std::span<const skeleton::MeasureInput> crops,
                      std::span<const skeleton::MeasureNeighbor> neighbors,
                      std::span<const StaffSymbols> symbols,
                      const StaffSymbolOptions::Connectors& connector_options) {
    std::vector<ConnectorMark> appended;
    const skeleton::MeasureInput& left_crop = crops[index];
    const skeleton::MeasureInput& right_crop = crops[index + 1];
    if (!adjacent(left_crop, neighbors[index]) || symbols[index].noteheads.empty() ||
        symbols[index + 1].noteheads.empty()) {
        return appended;
    }
    common::Image left_scratch;
    common::Image right_scratch;
    const common::Image& left_image = detail::staff_input(left_crop, left_scratch);
    const common::Image& right_image = detail::staff_input(right_crop, right_scratch);
    const int dy = left_crop.staff_lines.empty() || right_crop.staff_lines.empty()
                       ? 0
                       : static_cast<int>(std::lround(left_crop.staff_lines.front() -
                                                      right_crop.staff_lines.front()));
    // 旧 8px 下限等价于 4deg 在 deg<2 时的退化；用 2deg 下限表达同一阈值，不留 px 决策门。
    if (std::abs(dy) > static_cast<int>(std::lround(
                           kMaxLineShiftDeg * std::max(2.0, static_cast<double>(left_crop.deg))))) {
        return appended;
    }
    int right_top = 0;
    const common::Image combined = concat_staff(left_image, right_image, dy, &right_top);
    if (combined.empty() || left_crop.staff_lines.size() < 2) {
        return appended;
    }
    const double deg = left_crop.deg;
    if (!(deg > 0.0)) {
        return appended;
    }
    const int left_top = std::max(0, -dy);

    const std::size_t left_count = symbols[index].noteheads.size();
    std::vector<NoteHead> heads;
    heads.reserve(left_count + symbols[index + 1].noteheads.size());
    append_shifted_heads(symbols[index].noteheads, 0, left_top, &heads);
    append_shifted_heads(symbols[index + 1].noteheads, left_image.width, right_top, &heads);

    std::vector<Stem> stems;
    append_shifted_stems(symbols[index].stems, 0, left_top, &stems);
    append_shifted_stems(symbols[index + 1].stems, left_image.width, right_top, &stems);
    std::vector<BeamMark> beams;
    append_shifted_beams(symbols[index].beams, 0, left_top, &beams);
    append_shifted_beams(symbols[index + 1].beams, left_image.width, right_top, &beams);
    std::vector<FlagMark> flags;
    append_shifted_flags(symbols[index].flags, 0, left_top, &flags);
    append_shifted_flags(symbols[index + 1].flags, left_image.width, right_top, &flags);

    // 跨格补检只消费 Otsu 墨图，不读 float/rich/临时记号/白环；直接造同一张 ink_full，
    // staff_lines 换到拼接图帧（左格抬到 left_top；不再构造整份 MeasureInput 深拷贝）。
    std::vector<float> staff_lines = left_crop.staff_lines;
    for (float& line : staff_lines) {
        line += static_cast<float>(left_top);
    }
    const cv::Mat gray = detail::to_gray(combined);
    const cv::Mat ink_full = detail::ink_mask(gray, detail::otsu_threshold(gray));
    cv::Mat clean = detail::staff::clean_staff_marks(ink_full, staff_lines, stems, beams, flags);
    detail::staff::bridge_stem_gaps(clean, stems, deg);
    std::vector<ConnectorMark> found;
    detail::staff::detect_connectors(std::move(clean), deg, heads, connector_options, found);
    for (ConnectorMark connector : found) {
        if (!crosses_boundary(connector, left_count) ||
            !(connector.box.x < left_image.width && connector.box.x1() > left_image.width)) {
            continue;
        }
        // 跨小节 tie 的语义目标是右侧小节（tie_in）；挂到右格后 staff 记号的逐格
        // expected/actual 才能按同一 cell 对齐。坐标换算回右格 staff 图。
        connector.box.x -= left_image.width;
        connector.box.y -= right_top;
        for (common::PointF& point : connector.points) {
            point.x -= static_cast<float>(left_image.width);
            point.y -= static_cast<float>(right_top);
        }
        if (connector.from_head >= static_cast<int>(left_count)) {
            connector.from_head -= static_cast<int>(left_count);
        } else {
            connector.from_head = -1;
        }
        if (connector.to_head >= static_cast<int>(left_count)) {
            connector.to_head -= static_cast<int>(left_count);
        } else {
            connector.to_head = -1;
        }
        const auto duplicate = [&connector](const ConnectorMark& item) {
            return item.kind == connector.kind && std::abs(item.box.x - connector.box.x) <= 2 &&
                   std::abs(item.box.y - connector.box.y) <= 2 &&
                   std::abs(item.box.width - connector.box.width) <= 2;
        };
        const auto& existing = symbols[index + 1].connectors;
        if (std::none_of(existing.begin(), existing.end(), duplicate) &&
            std::none_of(appended.begin(), appended.end(), duplicate)) {
            appended.push_back(std::move(connector));
        }
    }
    return appended;
}

} // namespace

void complete_cross_measure_connectors(std::span<const skeleton::MeasureInput> crops,
                                       std::span<const skeleton::MeasureNeighbor> neighbors,
                                       std::span<StaffSymbols> symbols) {
    const std::size_t count = std::min(crops.size(), symbols.size());
    if (count < 2) {
        return;
    }
    const std::size_t pair_count = std::min(count, neighbors.size() + 1);
    StaffSymbolOptions options;
    // 跨小节弧的跨度包含两格首尾音符，常大于单格内的 max_span；只给这条补检按格数放宽。
    options.connectors.max_span_deg *= kCrossSpanFactorRatio;
    // 各相邻对只写右格 connectors、彼此独立；先并行算各自新增弧，再按 pair 下标合并。
    std::vector<std::vector<ConnectorMark>> appended(pair_count - 1);
    detail::staff::parallel_for_pairs(appended.size(), [&](std::size_t index) {
        appended[index] =
            cross_pair_connectors(index, crops, neighbors, symbols, options.connectors);
    });
    for (std::size_t index = 0; index + 1 < pair_count; ++index) {
        auto& target = symbols[index + 1].connectors;
        for (ConnectorMark& connector : appended[index]) {
            target.push_back(std::move(connector));
        }
    }
}

} // namespace aiaomr::measure
