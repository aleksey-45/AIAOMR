// measure 残差墨迹覆盖审计（mask 精修版，task-34）：检测完符号后统计“未被解释的墨迹”像素。
// v3 M5（task-80）：按用户决策只保留 mask/覆盖率统计，不再生成 uncovered candidate/site，
// 也不再做候选形状复核与 label/排序；audit.json 的 candidates 恒为空（结构兼容）。
//
// mask 四通道（见 docs/plan/20261129mask_refine_plan.md §3）：
//   hard_structure：谱线/TAB 弦线中心 ±1px、图像边界、已知 barline 窄条（必须 mask）；
//   soft_structure：线宽带/符干/beam 邻域（只做降权，不删除像素）；
//   symbol_shape  ：已检出符号的精确形状（符头椭圆/符干线段/beam quad/符尾中心线/休止字形/
//                   附点/临时记号/连音弧折线/TAB 证据框），不是整块 bbox；
//   ui/header     ：饱和彩色 UI + skeleton 给出的排除区（局部，不整块）。
//
// 残差：不做全局长横/长竖形态学删除；只统计 residual 像素/连通域与 mask 覆盖率。
#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure {
namespace {

using common::Rect;

// 标定常量（mask 精修版；单位 deg = 谱线间距，px 为像素）。
constexpr double kBorderMarginDeg = 0.1;     // 图像边界硬 mask 宽度（deg 归一化）
constexpr double kSoftLineBandPx = 2.0;     // 线中心两侧软带半径（降权，不删除）
constexpr double kContentZoneStaffDeg = 1.6;    // 谱表上下扩展：有效字形行区带
constexpr double kContentZoneTabDeg = 1.5;      // TAB 行区上下扩展（有效字形行区带）
// UI/灰字：用“相对页面白场”的灰度比，替代绝对灰度（train 分位；无 unit 特判）。
// beam 形状 mask 的膨胀 = 线宽比例（替代固定 px pad/尾部延长）。
constexpr double kBeamMaskPadDeg = 0.1;
// mask 覆盖异常阈值（发给 mask_blindspot）。
constexpr double kMaskSuspiciousSymbolRatio = 0.60;
constexpr double kMaskSuspiciousTotalRatio = 0.90;

struct AuditMasks {
    cv::Mat hard_structure;
    cv::Mat soft_structure;
    cv::Mat symbol_shape;
    cv::Mat ui;
    cv::Mat header;
};

struct MaskStats {
    double hard_ratio{0.0};
    double soft_ratio{0.0};
    double symbol_ratio{0.0};
    double ui_ratio{0.0};
    double header_ratio{0.0};
};

cv::Mat to_gray(const common::Image& image) {
    cv::Mat gray(image.height, image.width, CV_8UC1);
    for (int y = 0; y < image.height; ++y) {
        const uint8_t* source = image.row(y);
        uint8_t* target = gray.ptr<uint8_t>(y);
        for (int x = 0; x < image.width; ++x) {
            if (image.channels == 1) {
                target[x] = source[x];
            } else {
                const int offset = x * image.channels;
                target[x] = static_cast<uint8_t>(
                    (static_cast<int>(source[offset]) + source[offset + 1] +
                     source[offset + 2]) /
                    3);
            }
        }
    }
    return gray;
}

// Otsu 强墨 + 与强墨 8 连通的弱墨（抗锯齿边），避免只保留笔画核心。
cv::Mat binary_ink_hysteresis(const cv::Mat& gray, double weak_ratio = 0.4) {
    cv::Mat binary = cv::Mat::zeros(gray.size(), CV_8UC1);
    if (gray.empty()) {
        return binary;
    }
    cv::Mat scratch;
    const double otsu =
        cv::threshold(gray, scratch, 0, 255, cv::THRESH_BINARY_INV | cv::THRESH_OTSU);
    if (otsu <= 0.0) {
        return binary;
    }
    const int strong = std::max(1, static_cast<int>(std::lround(otsu)));
    const double ratio = std::clamp(weak_ratio, 0.0, 1.0);
    const int weak = std::min(255, static_cast<int>(std::lround(otsu + ratio * (255.0 - otsu))));
    std::vector<int> stack;
    stack.reserve(4096);
    const int cols = gray.cols;
    for (int y = 0; y < gray.rows; ++y) {
        const uint8_t* row = gray.ptr<uint8_t>(y);
        uint8_t* out = binary.ptr<uint8_t>(y);
        for (int x = 0; x < cols; ++x) {
            if (row[x] <= strong) {
                out[x] = 255;
                stack.push_back(y * cols + x);
            }
        }
    }
    static constexpr int kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static constexpr int kDy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    while (!stack.empty()) {
        const int index = stack.back();
        stack.pop_back();
        const int y = index / cols;
        const int x = index % cols;
        for (int k = 0; k < 8; ++k) {
            const int nx = x + kDx[k];
            const int ny = y + kDy[k];
            if (nx < 0 || ny < 0 || nx >= cols || ny >= gray.rows) {
                continue;
            }
            uint8_t& target = binary.at<uint8_t>(ny, nx);
            if (target == 0 && gray.at<uint8_t>(ny, nx) <= weak) {
                target = 255;
                stack.push_back(ny * cols + nx);
            }
        }
    }
    return binary;
}

cv::Mat image_to_bgr(const common::Image& image) {
    cv::Mat canvas(image.height, image.width,
                   image.channels == 3 ? CV_8UC3 : CV_8UC1,
                   const_cast<uint8_t*>(image.pixels.data()));
    if (image.channels == 3) {
        return canvas.clone();
    }
    cv::Mat color;
    cv::cvtColor(canvas, color, cv::COLOR_GRAY2BGR);
    return color;
}

// 饱和色 + 亮度 = 视频 UI/播放器高亮；膨胀后进 ui mask。
void add_ui_mask(const cv::Mat& bgr, cv::Mat& ui) {
    if (bgr.empty() || bgr.channels() != 3) {
        return;
    }
    cv::Mat hsv;
    cv::cvtColor(bgr, hsv, cv::COLOR_BGR2HSV);
    std::vector<cv::Mat> channels;
    cv::split(hsv, channels);
    cv::Mat saturated;
    cv::threshold(channels[1], saturated, 90, 255, cv::THRESH_BINARY);
    cv::Mat bright;
    cv::threshold(channels[2], bright, 70, 255, cv::THRESH_BINARY);
    cv::Mat mask;
    cv::bitwise_and(saturated, bright, mask);
    cv::dilate(mask, mask,
               cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3)));
    cv::bitwise_or(ui, mask, ui);
}

void fill_rect(cv::Mat& mask, const Rect& box, int pad) {
    if (box.empty()) {
        return;
    }
    const int x0 = std::max(0, box.x - pad);
    const int y0 = std::max(0, box.y - pad);
    const int x1 = std::min(mask.cols - 1, box.x1() - 1 + pad);
    const int y1 = std::min(mask.rows - 1, box.y1() - 1 + pad);
    if (x1 < x0 || y1 < y0) {
        return;
    }
    cv::rectangle(mask, cv::Point(x0, y0), cv::Point(x1, y1), 255, -1);
}

void fill_points(cv::Mat& mask, const std::vector<common::PointF>& points, int radius) {
    for (const common::PointF& point : points) {
        const int x = static_cast<int>(std::lround(point.x));
        const int y = static_cast<int>(std::lround(point.y));
        if (x < 0 || y < 0 || x >= mask.cols || y >= mask.rows) {
            continue;
        }
        cv::circle(mask, cv::Point(x, y), std::max(1, radius), 255, -1);
    }
}

void polyline_mask(cv::Mat& mask, const std::vector<common::PointF>& points, int thickness) {
    if (points.size() < 2) {
        return;
    }
    std::vector<cv::Point> polyline;
    polyline.reserve(points.size());
    for (const common::PointF& point : points) {
        polyline.emplace_back(static_cast<int>(std::lround(point.x)),
                              static_cast<int>(std::lround(point.y)));
    }
    cv::polylines(mask, std::vector<std::vector<cv::Point>>{polyline}, false, 255,
                  std::max(1, thickness));
}

void quad_mask(cv::Mat& mask, const std::array<common::PointF, 4>& quad, int pad) {
    std::vector<cv::Point> polygon;
    polygon.reserve(quad.size());
    for (const common::PointF& point : quad) {
        polygon.emplace_back(static_cast<int>(std::lround(point.x)),
                             static_cast<int>(std::lround(point.y)));
    }
    if (polygon.size() < 3) {
        return;
    }
    cv::fillPoly(mask, std::vector<std::vector<cv::Point>>{polygon}, 255);
    cv::polylines(mask, std::vector<std::vector<cv::Point>>{polygon}, true, 255,
                  std::max(1, pad * 2));
}

Rect offset_rect(const Rect& box, int dx, int dy) {
    return Rect{box.x + dx, box.y + dy, box.width, box.height};
}

// 行线并入 crop.image 坐标：优先 rows[].local_box，其次 *_local_box，最后原值。
std::vector<float> lines_in_crop(const skeleton::MeasureCrop& crop,
                                 const std::vector<float>& direct,
                                 std::vector<skeleton::RowKind> wanted,
                                 const std::optional<Rect>& local_box) {
    std::vector<float> lines;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (std::find(wanted.begin(), wanted.end(), row.kind) == wanted.end()) {
            continue;
        }
        if (row.lines.empty()) {
            continue;
        }
        const int offset = row.local_box.empty() ? 0 : row.local_box.y;
        for (const float line : row.lines) {
            lines.push_back(line + static_cast<float>(offset));
        }
        break;
    }
    if (lines.empty() && !direct.empty()) {
        const int offset = local_box.has_value() && !local_box->empty() ? local_box->y : 0;
        for (const float line : direct) {
            lines.push_back(line + static_cast<float>(offset));
        }
    }
    return lines;
}

// ---- mask 构建 -------------------------------------------------------------

// 行线实际厚度：沿行线取几列，量穿过该行的竖向暗 run，取中位数。
int measured_line_thickness(const cv::Mat& ink, int y, int width) {
    std::vector<int> runs;
    for (int x = 4; x < width - 4; x += 8) {
        int top = y;
        while (top > y - 6 && top > 0 && ink.at<uint8_t>(top - 1, x) != 0) {
            --top;
        }
        int bottom = y;
        while (bottom < y + 6 && bottom + 1 < ink.rows && ink.at<uint8_t>(bottom + 1, x) != 0) {
            ++bottom;
        }
        if (top <= y && bottom >= y) {
            runs.push_back(bottom - top + 1);
        }
    }
    if (runs.empty()) {
        return 3;
    }
    std::nth_element(runs.begin(), runs.begin() + static_cast<std::ptrdiff_t>(runs.size() / 2),
                     runs.end());
    return runs[runs.size() / 2];
}

void draw_hard_line(const cv::Mat& ink, int y, int width, cv::Mat& hard) {
    if (y < 0 || y >= ink.rows) {
        return;
    }
    const int measured = measured_line_thickness(ink, y, width);
    const int thickness = std::clamp(measured + 2, 3, 7);
    cv::line(hard, cv::Point(0, y), cv::Point(width - 1, y), 255, thickness);
}

void build_hard_structure(const cv::Mat& ink, const std::vector<float>& staff_lines,
                          const std::vector<float>& tab_lines, int width, int height,
                          double deg, cv::Mat& hard) {
    for (const float line : staff_lines) {
        draw_hard_line(ink, static_cast<int>(std::lround(line)), width, hard);
    }
    for (const float line : tab_lines) {
        draw_hard_line(ink, static_cast<int>(std::lround(line)), width, hard);
    }
    // 已知 barline：裁片两端窄竖条（骨架保证裁片从 barline 起止）。
    const int border_px = std::max(1, static_cast<int>(std::lround(kBorderMarginDeg * deg)));
    cv::rectangle(hard, cv::Point(0, 0), cv::Point(border_px - 1, height - 1), 255, -1);
    cv::rectangle(hard, cv::Point(width - border_px, 0), cv::Point(width - 1, height - 1),
                  255, -1);
}

void build_soft_structure(const std::vector<float>& staff_lines,
                          const std::vector<float>& tab_lines,
                          const std::vector<Rect>& stem_boxes, int width, int height,
                          cv::Mat& soft) {
    std::vector<float> lines = staff_lines;
    lines.insert(lines.end(), tab_lines.begin(), tab_lines.end());
    for (const float line : lines) {
        const int y = static_cast<int>(std::lround(line));
        if (y < 0 || y >= height) {
            continue;
        }
        cv::line(soft, cv::Point(0, y), cv::Point(width - 1, y), 255,
                 static_cast<int>(std::lround(kSoftLineBandPx * 2.0)));
    }
    for (const Rect& box : stem_boxes) {
        fill_rect(soft, box, 1);
    }
}

void build_symbol_shape(const StaffSymbols& symbols, const RestData& rests,
                        const MeasureData& data, int staff_offset_x, int staff_offset_y,
                        int tab_offset_x, int tab_offset_y, double deg, cv::Mat& symbol) {
    for (const NoteHead& head : symbols.noteheads) {
        const float cx = head.cx + static_cast<float>(staff_offset_x);
        const float cy = head.cy + static_cast<float>(staff_offset_y);
        double axis_x = head.ellipse_width_deg * deg / 2.0;
        double axis_y = head.ellipse_height_deg * deg / 2.0;
        if (axis_x < 1.0 || axis_y < 1.0) {
            // 没有椭圆几何的旧数据回退到 box 填充（pad 0）。
            fill_rect(symbol, offset_rect(head.box, staff_offset_x, staff_offset_y), 0);
            continue;
        }
        cv::ellipse(symbol, cv::Point(static_cast<int>(std::lround(cx)),
                                      static_cast<int>(std::lround(cy))),
                    cv::Size(static_cast<int>(std::lround(axis_x)),
                             static_cast<int>(std::lround(axis_y))),
                    head.ellipse_angle_deg, 0.0, 360.0, 255, -1);
    }
    for (const Stem& stem : symbols.stems) {
        cv::line(symbol,
                 cv::Point(static_cast<int>(std::lround(stem.x + staff_offset_x)),
                           static_cast<int>(std::lround(stem.y_top + staff_offset_y))),
                 cv::Point(static_cast<int>(std::lround(stem.x + staff_offset_x)),
                           static_cast<int>(std::lround(stem.y_bottom + staff_offset_y))),
                 255, 2);
    }
    for (const BeamMark& beam : symbols.beams) {
        std::array<common::PointF, 4> quad{};
        for (std::size_t i = 0; i < quad.size(); ++i) {
            quad[i] = common::PointF{beam.quad[i].x + static_cast<float>(staff_offset_x),
                                     beam.quad[i].y + static_cast<float>(staff_offset_y)};
        }
        quad_mask(symbol, quad, std::max(1, static_cast<int>(std::lround(kBeamMaskPadDeg * deg))));
    }
    for (const FlagMark& flag : symbols.flags) {
        std::vector<common::PointF> centerline;
        centerline.reserve(flag.centerline.size());
        for (const common::PointF& point : flag.centerline) {
            centerline.push_back(common::PointF{point.x + static_cast<float>(staff_offset_x),
                                                point.y + static_cast<float>(staff_offset_y)});
        }
        polyline_mask(symbol, centerline, 2);
        std::vector<common::PointF> ink_points;
        ink_points.reserve(flag.ink.size());
        for (const common::PointF& point : flag.ink) {
            ink_points.push_back(common::PointF{point.x + static_cast<float>(staff_offset_x),
                                                point.y + static_cast<float>(staff_offset_y)});
        }
        fill_points(symbol, ink_points, 1);
    }
    for (const ConnectorMark& connector : symbols.connectors) {
        std::vector<common::PointF> points;
        points.reserve(connector.points.size());
        for (const common::PointF& point : connector.points) {
            points.push_back(common::PointF{point.x + static_cast<float>(staff_offset_x),
                                            point.y + static_cast<float>(staff_offset_y)});
        }
        polyline_mask(symbol, points, 2);
        if (points.empty()) {
            fill_rect(symbol, offset_rect(connector.box, staff_offset_x, staff_offset_y), 0);
        }
    }
    for (const Accidental& accidental : symbols.accidentals) {
        // 临时记号用实际 ink 轮廓不可得：用紧 bbox（证据框本身贴合字形）。
        fill_rect(symbol, offset_rect(accidental.box, staff_offset_x, staff_offset_y), 0);
    }
    const int dot_radius = std::max(1, static_cast<int>(std::lround(0.15 * deg)));
    for (const DotMark& dot : symbols.dots) {
        cv::circle(symbol,
                   cv::Point(static_cast<int>(std::lround(dot.center_x)) + staff_offset_x,
                             static_cast<int>(std::lround(dot.center_y)) + staff_offset_y),
                   dot_radius, 255, -1);
    }
    for (const StaffRest& rest : rests.rests) {
        fill_rect(symbol, offset_rect(rest.box, staff_offset_x, staff_offset_y), 0);
        for (const Rect& hook : rest.hook_boxes) {
            fill_rect(symbol, offset_rect(hook, staff_offset_x, staff_offset_y), 0);
        }
        for (const Rect& dot_box : rest.dot_boxes) {
            fill_rect(symbol, offset_rect(dot_box, staff_offset_x, staff_offset_y), 0);
        }
    }
    // TAB 读数证据框（已检出数字/tie/mute/slide）：形状即证据框，pad 0。
    for (const Evidence& evidence : data.evidence) {
        const bool is_content = evidence.kind == "tab_digit" || evidence.kind == "tab_tie" ||
                                evidence.kind == "tab_mute" || evidence.kind == "tab_slide";
        if (!is_content) {
            continue;
        }
        // L1：TAB evidence 不再用固定 pad；在 audit_measure 里并入“evidence∪同列 ink 连通域”。
        fill_rect(symbol, offset_rect(evidence.box, tab_offset_x, tab_offset_y), 0);
    }
    for (const Evidence& evidence : rests.evidence) {
        fill_rect(symbol, offset_rect(evidence.box, staff_offset_x, staff_offset_y), 0);
    }
    for (const Evidence& evidence : symbols.evidence) {
        fill_rect(symbol, offset_rect(evidence.box, staff_offset_x, staff_offset_y), 0);
    }
}

void build_header_mask(const skeleton::MeasureCrop& crop, cv::Mat& header) {
    // L0 页面结构：skeleton 已知的 signature/time 排除区 + number 行（号行）整条带。
    for (const Rect& exclusion : crop.glyph_exclusions) {
        fill_rect(header, exclusion, 0);
    }
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (row.kind != common::RowKind::kNumber || row.local_box.empty()) {
            continue;
        }
        fill_rect(header, row.local_box, 0);
    }
}

MaskStats compute_mask_stats(const cv::Mat& ink, const cv::Mat& valid_region,
                             const AuditMasks& masks) {
    MaskStats stats;
    const int valid = cv::countNonZero(valid_region);
    if (valid <= 0) {
        return stats;
    }
    cv::Mat valid_ink;
    cv::bitwise_and(ink, valid_region, valid_ink);
    const auto ratio = [valid, &valid_ink](const cv::Mat& mask) {
        cv::Mat both;
        cv::bitwise_and(mask, valid_ink, both);
        return static_cast<double>(cv::countNonZero(both)) / valid;
    };
    stats.hard_ratio = ratio(masks.hard_structure);
    stats.soft_ratio = ratio(masks.soft_structure);
    stats.symbol_ratio = ratio(masks.symbol_shape);
    stats.ui_ratio = ratio(masks.ui);
    stats.header_ratio = ratio(masks.header);
    return stats;
}

}  // namespace

std::string_view residual_guess_name(ResidualGuess guess) {
    switch (guess) {
        case ResidualGuess::kHead: return "head";
        case ResidualGuess::kRest: return "rest";
        case ResidualGuess::kTabDigit: return "tab_digit";
        case ResidualGuess::kOther: return "other";
    }
    return "other";
}

Result<CoverageAudit> audit_measure(const skeleton::MeasureCrop& crop,
                                    const MeasureData& data, const RestData& rests,
                                    const StaffSymbols& symbols,
                                    const AuditOptions& options) {
    CoverageAudit audit;
    audit.index = crop.index;
    if (crop.image.empty() || crop.deg <= 0.0f) {
        audit.warnings.push_back({"audit_unsupported",
                                  "residual audit skipped: empty crop or invalid deg",
                                  std::nullopt});
        return audit;
    }
    const double deg = crop.deg;
    const int width = crop.image.width;
    const int height = crop.image.height;

    const std::optional<Rect> staff_local =
        crop.staff_local_box.empty() ? std::nullopt : std::optional<Rect>(crop.staff_local_box);
    const std::optional<Rect> tab_local =
        crop.tab_local_box.empty() ? std::nullopt : std::optional<Rect>(crop.tab_local_box);
    const std::vector<float> staff_lines =
        lines_in_crop(crop, crop.staff_lines, {skeleton::RowKind::kStaff}, staff_local);
    const std::vector<float> tab_lines =
        lines_in_crop(crop, crop.tab_lines, {skeleton::RowKind::kTab}, tab_local);
    const int staff_offset_x = staff_local.has_value() ? staff_local->x : 0;
    const int staff_offset_y = staff_local.has_value() ? staff_local->y : 0;
    const int tab_offset_x = tab_local.has_value() ? tab_local->x : 0;
    const int tab_offset_y = tab_local.has_value() ? tab_local->y : 0;

    const cv::Mat bgr = image_to_bgr(crop.image);
    const cv::Mat gray = to_gray(crop.image);
    const cv::Mat ink = binary_ink_hysteresis(gray);

    double staff_top = 0.0;
    double staff_bottom = 0.0;
    if (!staff_lines.empty()) {
        staff_top = *std::min_element(staff_lines.begin(), staff_lines.end());
        staff_bottom = *std::max_element(staff_lines.begin(), staff_lines.end());
    }
    double tab_top = 0.0;
    double tab_bottom = 0.0;
    if (!tab_lines.empty()) {
        tab_top = *std::min_element(tab_lines.begin(), tab_lines.end());
        tab_bottom = *std::max_element(tab_lines.begin(), tab_lines.end());
    }

    // 1) 四通道 mask。
    AuditMasks masks;
    masks.hard_structure = cv::Mat::zeros(ink.size(), CV_8U);
    masks.soft_structure = cv::Mat::zeros(ink.size(), CV_8U);
    masks.symbol_shape = cv::Mat::zeros(ink.size(), CV_8U);
    masks.ui = cv::Mat::zeros(ink.size(), CV_8U);
    masks.header = cv::Mat::zeros(ink.size(), CV_8U);
    build_hard_structure(ink, staff_lines, tab_lines, width, height, deg,
                         masks.hard_structure);
    std::vector<Rect> stem_boxes;
    stem_boxes.reserve(symbols.stems.size());
    for (const Stem& stem : symbols.stems) {
        stem_boxes.push_back(offset_rect(stem.box, staff_offset_x, staff_offset_y));
    }
    build_soft_structure(staff_lines, tab_lines, stem_boxes, width, height,
                         masks.soft_structure);
    build_symbol_shape(symbols, rests, data, staff_offset_x, staff_offset_y, tab_offset_x,
                       tab_offset_y, deg, masks.symbol_shape);
    // L1：TAB evidence ∪ 同列 ink 连通域（替代固定 pad 6/8/12）。做法：在“ink - hard lines”
    // 上取连通域，凡与 evidence 框（外扩 1px）相交的连通域整体并入 symbol_shape。
    {
        cv::Mat hard_inverse_l1;
        cv::bitwise_not(masks.hard_structure, hard_inverse_l1);
        cv::Mat glyph_ink;
        cv::bitwise_and(ink, hard_inverse_l1, glyph_ink);
        cv::Mat glyph_labels;
        cv::Mat glyph_stats;
        cv::Mat glyph_centroids;
        const int glyph_count =
            cv::connectedComponentsWithStats(glyph_ink, glyph_labels, glyph_stats,
                                             glyph_centroids, 8);
        std::vector<uint8_t> explained_components(static_cast<std::size_t>(glyph_count), 0);
        for (const Evidence& evidence : data.evidence) {
            const bool content = evidence.kind == "tab_digit" ||
                                 evidence.kind == "tab_tie" ||
                                 evidence.kind == "tab_mute" ||
                                 evidence.kind == "tab_slide";
            if (!content) {
                continue;
            }
            const Rect box = offset_rect(evidence.box, tab_offset_x, tab_offset_y);
            const int x0 = std::max(0, box.x - 1);
            const int y0 = std::max(0, box.y - 1);
            const int x1 = std::min(width, box.x1() + 1);
            const int y1 = std::min(height, box.y1() + 1);
            if (x1 <= x0 || y1 <= y0) {
                continue;
            }
            for (int y = y0; y < y1; ++y) {
                const int* label_row = glyph_labels.ptr<int>(y);
                for (int x = x0; x < x1; ++x) {
                    const int label = label_row[x];
                    if (label > 0) {
                        explained_components[static_cast<std::size_t>(label)] = 1;
                    }
                }
            }
        }
        for (int label = 1; label < glyph_count; ++label) {
            if (explained_components[static_cast<std::size_t>(label)] == 0) {
                continue;
            }
            const int x = glyph_stats.at<int>(label, cv::CC_STAT_LEFT);
            const int y = glyph_stats.at<int>(label, cv::CC_STAT_TOP);
            const int w = glyph_stats.at<int>(label, cv::CC_STAT_WIDTH);
            const int h = glyph_stats.at<int>(label, cv::CC_STAT_HEIGHT);
            fill_rect(masks.symbol_shape, Rect{x, y, w, h}, 0);
        }
    }
    // 符号形状 mask pad 1px：覆盖抗锯齿边（否则已检符号边缘会残留细圈）。
    cv::dilate(masks.symbol_shape, masks.symbol_shape,
               cv::getStructuringElement(cv::MORPH_RECT, cv::Size(5, 5)));
    add_ui_mask(bgr, masks.ui);
    build_header_mask(crop, masks.header);

    // 2) explained = hard ∪ symbol ∪ ui ∪ header；soft 只做降权/adjacent 标记，不删除像素。
    cv::Mat explained = cv::Mat::zeros(ink.size(), CV_8U);
    cv::bitwise_or(masks.hard_structure, masks.symbol_shape, explained);
    cv::bitwise_or(explained, masks.ui, explained);
    cv::bitwise_or(explained, masks.header, explained);
    cv::Mat residual;
    cv::Mat explained_inverse;
    cv::bitwise_not(explained, explained_inverse);
    cv::bitwise_and(ink, explained_inverse, residual);

    // L0 页面结构：rows 已知的“音乐行区”（staff/TAB 行线范围）；区外=号行/页边/标题等结构。
    double music_top = 0.0;
    double music_bottom = static_cast<double>(height);
    {
        std::vector<float> music_lines = staff_lines;
        music_lines.insert(music_lines.end(), tab_lines.begin(), tab_lines.end());
        if (!music_lines.empty()) {
            music_top = *std::min_element(music_lines.begin(), music_lines.end());
            music_bottom = *std::max_element(music_lines.begin(), music_lines.end());
        }
    }

    // 行区带：只用于 ratio 分母与位置分区（不再整块 mask）。
    double zone_top = 0.0;
    double zone_bottom = static_cast<double>(height);
    const bool has_staff = !staff_lines.empty();
    const bool has_tab = !tab_lines.empty();
    if (has_staff && has_tab) {
        zone_top = std::max(0.0, std::min(staff_top, tab_top) - kContentZoneStaffDeg * deg);
        zone_bottom = std::min(static_cast<double>(height),
                               std::max(staff_bottom, tab_bottom) + kContentZoneStaffDeg * deg);
    } else if (has_staff) {
        zone_top = std::max(0.0, staff_top - kContentZoneStaffDeg * deg);
        zone_bottom = std::min(static_cast<double>(height),
                               staff_bottom + kContentZoneStaffDeg * deg);
    } else if (has_tab) {
        zone_top = std::max(0.0, tab_top - kContentZoneTabDeg * deg);
        zone_bottom = std::min(static_cast<double>(height),
                               tab_bottom + kContentZoneTabDeg * deg);
    }
    cv::Mat valid_region = cv::Mat::zeros(ink.size(), CV_8U);
    cv::rectangle(valid_region, cv::Point(0, static_cast<int>(zone_top)),
                  cv::Point(width - 1, static_cast<int>(zone_bottom)), 255, -1);
    // 有效字形墨迹：行区带内、去掉 hard mask（谱线/边界）。
    cv::Mat valid_ink;
    cv::Mat hard_inverse;
    cv::bitwise_not(masks.hard_structure, hard_inverse);
    cv::bitwise_and(ink, valid_region, valid_ink);
    cv::bitwise_and(valid_ink, hard_inverse, valid_ink);
    const int valid_pixels = cv::countNonZero(valid_ink);
    cv::bitwise_and(residual, valid_region, residual);
    const int residual_pixels = cv::countNonZero(residual);
    audit.uncovered_ink_ratio =
        valid_pixels > 0 ? static_cast<double>(residual_pixels) / valid_pixels : 0.0;
    const MaskStats mask_stats = compute_mask_stats(ink, valid_region, masks);

    // 3) 残差连通域：只统计像素/连通域数量，不生成 candidate/site。
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int component_count =
        cv::connectedComponentsWithStats(residual, labels, stats, centroids, 8);
    // 4) 归一化指标（task-36 口径）：分母只用内容墨迹/已检符号数，不用整页像素。
    //    task-80：不再有 uncovered candidate/site，候选/标签/site 字段保持结构兼容但为 0。
    {
        cv::Mat content_mask;
        cv::Mat hard_ui_header;
        cv::bitwise_or(masks.hard_structure, masks.ui, hard_ui_header);
        cv::bitwise_or(hard_ui_header, masks.header, hard_ui_header);
        cv::Mat hard_ui_header_inverse;
        cv::bitwise_not(hard_ui_header, hard_ui_header_inverse);
        cv::bitwise_and(ink, hard_ui_header_inverse, content_mask);
        cv::Mat symbol_ink;
        cv::bitwise_and(content_mask, masks.symbol_shape, symbol_ink);
        cv::Mat residual_content;
        cv::bitwise_and(residual, hard_ui_header_inverse, residual_content);
        const int symbol_ink_pixels = cv::countNonZero(symbol_ink);
        const int residual_ink_pixels = cv::countNonZero(residual_content);
        audit.metrics.residual_ink_pixels = residual_ink_pixels;
        audit.metrics.symbol_ink_pixels = symbol_ink_pixels;
        const int ink_denominator = residual_ink_pixels + symbol_ink_pixels;
        audit.metrics.unexplained_ink_rate =
            ink_denominator > 0
                ? static_cast<double>(residual_ink_pixels) / ink_denominator
                : 0.0;
        audit.metrics.explained_coverage =
            ink_denominator > 0
                ? static_cast<double>(symbol_ink_pixels) / ink_denominator
                : 0.0;
        int detected_symbols = static_cast<int>(symbols.noteheads.size()) +
                               static_cast<int>(symbols.stems.size()) +
                               static_cast<int>(symbols.beams.size()) +
                               static_cast<int>(symbols.flags.size()) +
                               static_cast<int>(symbols.connectors.size()) +
                               static_cast<int>(rests.rests.size());
        for (const Evidence& evidence : data.evidence) {
            const bool content = evidence.kind == "tab_digit" ||
                                 evidence.kind == "tab_tie" ||
                                 evidence.kind == "tab_mute" ||
                                 evidence.kind == "tab_slide";
            if (content) {
                ++detected_symbols;
            }
        }
        audit.metrics.detected_symbol_count = detected_symbols;
        // 候选/site 链路已删除：site 数、site_rate、site 面积、label/suppression 统计恒为 0。
        audit.metrics.candidates_removed = true;
        audit.metrics.site_count = 0;
        audit.metrics.site_rate_per_100_symbols = 0.0;
        audit.metrics.attachment_components = 0;
        audit.metrics.attachment_ratio = 0.0;
        audit.metrics.site_area_deg2_median = 0.0;
        audit.metrics.site_area_deg2_p90 = 0.0;
        audit.metrics.clipped_rate = 0.0;
        audit.metrics.by_label.clear();
        audit.metrics.suppressed_by.clear();
        audit.metrics.residual_components = std::max(0, component_count - 1);
        // mask 欠覆盖：symbol mask 邻域内、未被 symbol mask 解释的 ink 占比（像素级统计）。
        {
            const int near_px = std::max(1, static_cast<int>(std::lround(0.6 * deg)));
            cv::Mat near;
            cv::dilate(masks.symbol_shape, near,
                       cv::getStructuringElement(cv::MORPH_RECT,
                                                 cv::Size(near_px * 2 + 1, near_px * 2 + 1)));
            cv::Mat near_ink;
            cv::bitwise_and(near, content_mask, near_ink);
            cv::Mat symbol_inverse;
            cv::bitwise_not(masks.symbol_shape, symbol_inverse);
            cv::Mat undercovered;
            cv::bitwise_and(near_ink, symbol_inverse, undercovered);
            const int undercovered_pixels = cv::countNonZero(undercovered);
            audit.metrics.mask_undercover_rate =
                undercovered_pixels + symbol_ink_pixels > 0
                    ? static_cast<double>(undercovered_pixels) /
                          (undercovered_pixels + symbol_ink_pixels)
                    : 0.0;
        }
        audit.metrics.mask_coverage_hard = mask_stats.hard_ratio;
        audit.metrics.mask_coverage_soft = mask_stats.soft_ratio;
        audit.metrics.mask_coverage_symbol = mask_stats.symbol_ratio;
        audit.metrics.mask_coverage_ui = mask_stats.ui_ratio;
        audit.metrics.mask_coverage_header = mask_stats.header_ratio;
    }

    // 5) warning：只保留像素覆盖率类（uncovered_ink / mask_blindspot），无候选明细。
    if (audit.uncovered_ink_ratio >= options.min_uncovered_ratio) {
        audit.warnings.push_back(
            {"uncovered_ink",
             "uncovered ink ratio " + std::to_string(audit.uncovered_ink_ratio) + " (" +
                 std::to_string(residual_pixels) + "/" + std::to_string(valid_pixels) + " px)",
             std::nullopt});
    }
    bool mask_blindspot = mask_stats.symbol_ratio > kMaskSuspiciousSymbolRatio;
    if (mask_stats.symbol_ratio + mask_stats.hard_ratio + mask_stats.ui_ratio +
            mask_stats.header_ratio >
        kMaskSuspiciousTotalRatio) {
        mask_blindspot = true;
    }
    if (mask_blindspot) {
        char message[192];
        std::snprintf(message, sizeof(message),
                      "mask coverage hard=%.3f soft=%.3f symbol=%.3f ui=%.3f header=%.3f",
                      mask_stats.hard_ratio, mask_stats.soft_ratio, mask_stats.symbol_ratio,
                      mask_stats.ui_ratio, mask_stats.header_ratio);
        audit.warnings.push_back({"mask_blindspot", message, std::nullopt});
    }
    return audit;
}

}  // namespace aiaomr::measure
