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

// 跨小节补检只需灰度图：左右 staff 图各自先转灰，再按 dy/top_pad 对齐、白底填 255 拼接。
// 灰度化与白底都是逐像素运算，结果与旧「RGB 拼→灰」逐像素一致，但不再分配整张 RGB 拼接图。
cv::Mat concat_gray(const cv::Mat& left, const cv::Mat& right, int dy, int* right_top) {
    const int top_pad = std::max(0, -dy);
    const int right_top_value = top_pad + dy;
    *right_top = right_top_value;
    cv::Mat out(std::max(left.rows + top_pad, right_top_value + right.rows), left.cols + right.cols,
                CV_8UC1, cv::Scalar(255));
    for (int y = 0; y < left.rows; ++y) {
        std::memcpy(out.ptr<uint8_t>(top_pad + y), left.ptr<uint8_t>(y),
                    static_cast<std::size_t>(left.cols));
    }
    for (int y = 0; y < right.rows; ++y) {
        std::memcpy(out.ptr<uint8_t>(right_top_value + y) + left.cols, right.ptr<uint8_t>(y),
                    static_cast<std::size_t>(right.cols));
    }
    return out;
}

// staff_input 的 RGB scratch 只活到转灰为止：返回灰度图与对齐/空图判定要用的原始宽度、通道。
struct GrayStaff {
    cv::Mat gray;
    int width{0};
    int channels{0};
};

GrayStaff gray_staff(const skeleton::MeasureInput& crop, const common::Image* frame) {
    common::Image scratch;
    const common::Image& image = frame != nullptr ? *frame : detail::staff_input(crop, scratch);
    GrayStaff out;
    out.width = image.width;
    out.channels = image.channels;
    if (!image.empty()) {
        out.gray = detail::to_gray(image);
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
                      std::span<const common::Image* const> frames,
                      std::span<const skeleton::MeasureNeighbor> neighbors,
                      std::span<const StaffSymbols> symbols,
                      const StaffSymbolOptions::Connectors& connector_options) {
    std::vector<ConnectorMark> appended;
    const skeleton::MeasureInput& left_crop = crops[index];
    const skeleton::MeasureInput& right_crop = crops[index + 1];
    const common::Image* left_frame = index < frames.size() ? frames[index] : nullptr;
    const common::Image* right_frame = index + 1 < frames.size() ? frames[index + 1] : nullptr;
    if (!adjacent(left_crop, neighbors[index]) || symbols[index].noteheads.empty() ||
        symbols[index + 1].noteheads.empty()) {
        return appended;
    }
    const int dy = left_crop.staff_lines.empty() || right_crop.staff_lines.empty()
                       ? 0
                       : static_cast<int>(std::lround(left_crop.staff_lines.front() -
                                                      right_crop.staff_lines.front()));
    // 旧 8px 下限等价于 4deg 在 deg<2 时的退化；用 2deg 下限表达同一阈值，不留 px 决策门。
    if (std::abs(dy) > static_cast<int>(std::lround(
                           kMaxLineShiftDeg * std::max(2.0, static_cast<double>(left_crop.deg))))) {
        return appended;
    }
    if (left_crop.staff_lines.size() < 2) {
        return appended;
    }
    const double deg = left_crop.deg;
    if (!(deg > 0.0)) {
        return appended;
    }

    const std::size_t left_count = symbols[index].noteheads.size();
    int left_width = 0;
    int right_top = 0;
    cv::Mat clean;
    std::vector<NoteHead> heads;
    std::vector<Stem> stems;
    std::vector<BeamMark> beams;
    std::vector<FlagMark> flags;
    {
        // 灰度拼接与墨图只服务 clean_staff_marks；出完 clean 即释放，不再让 RGB 拼接图或
        // 灰度图活到 detect_connectors。
        cv::Mat ink_full;
        {
            cv::Mat gray;
            {
                const GrayStaff left = gray_staff(left_crop, left_frame);
                const GrayStaff right = gray_staff(right_crop, right_frame);
                if (left.gray.empty() || right.gray.empty() || left.channels != right.channels) {
                    return appended;
                }
                left_width = left.width;
                gray = concat_gray(left.gray, right.gray, dy, &right_top);
            }
            ink_full = detail::ink_mask(gray, detail::otsu_threshold(gray));
        }

        const int left_top = std::max(0, -dy);
        heads.reserve(left_count + symbols[index + 1].noteheads.size());
        append_shifted_heads(symbols[index].noteheads, 0, left_top, &heads);
        append_shifted_heads(symbols[index + 1].noteheads, left_width, right_top, &heads);

        append_shifted_stems(symbols[index].stems, 0, left_top, &stems);
        append_shifted_stems(symbols[index + 1].stems, left_width, right_top, &stems);
        append_shifted_beams(symbols[index].beams, 0, left_top, &beams);
        append_shifted_beams(symbols[index + 1].beams, left_width, right_top, &beams);
        append_shifted_flags(symbols[index].flags, 0, left_top, &flags);
        append_shifted_flags(symbols[index + 1].flags, left_width, right_top, &flags);

        // 跨格补检只消费 Otsu 墨图，不读 float/rich/临时记号/白环；直接造同一张 ink_full，
        // staff_lines 换到拼接图帧（左格抬到 left_top；不再构造整份 MeasureInput 深拷贝）。
        std::vector<float> staff_lines = left_crop.staff_lines;
        for (float& line : staff_lines) {
            line += static_cast<float>(left_top);
        }
        clean = detail::staff::clean_staff_marks(ink_full, staff_lines, stems, beams, flags);
    }
    detail::staff::bridge_stem_gaps(clean, stems, deg);
    std::vector<ConnectorMark> found;
    detail::staff::detect_connectors(std::move(clean), deg, heads, connector_options, found);
    for (ConnectorMark connector : found) {
        if (!crosses_boundary(connector, left_count) ||
            !(connector.box.x < left_width && connector.box.x1() > left_width)) {
            continue;
        }
        // 跨小节 tie 的语义目标是右侧小节（tie_in）；挂到右格后 staff 记号的逐格
        // expected/actual 才能按同一 cell 对齐。坐标换算回右格 staff 图。
        connector.box.x -= left_width;
        connector.box.y -= right_top;
        for (common::PointF& point : connector.points) {
            point.x -= static_cast<float>(left_width);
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

namespace detail {

void complete_cross_measure_connectors_frames(std::span<const skeleton::MeasureInput> crops,
                                              std::span<const common::Image* const> frames,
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
            cross_pair_connectors(index, crops, frames, neighbors, symbols, options.connectors);
    });
    for (std::size_t index = 0; index + 1 < pair_count; ++index) {
        auto& target = symbols[index + 1].connectors;
        for (ConnectorMark& connector : appended[index]) {
            target.push_back(std::move(connector));
        }
    }
}

} // namespace detail

void complete_cross_measure_connectors(std::span<const skeleton::MeasureInput> crops,
                                       std::span<const skeleton::MeasureNeighbor> neighbors,
                                       std::span<StaffSymbols> symbols) {
    // 公开入口：不传显式帧，按 crops 的 staff_image→staff_local_box→image 口径取图。
    detail::complete_cross_measure_connectors_frames(crops, {}, neighbors, symbols);
}

} // namespace aiaomr::measure
