// measure 残差墨迹覆盖审计（mask 精修版，task-34）：检测完符号后找“未被解释的墨迹”。
// 只报告、不猜音符：候选只给形状猜测 + 内部 reason/score（不改变检测输出）。
//
// mask 四通道（见 docs/plan/20261129mask_refine_plan.md §3）：
//   hard_structure：谱线/TAB 弦线中心 ±1px、图像边界、已知 barline 窄条（必须 mask）；
//   soft_structure：线宽带/符干/beam 邻域（只做降权，不删除像素）；
//   symbol_shape  ：已检出符号的精确形状（符头椭圆/符干线段/beam quad/符尾中心线/休止字形/
//                   附点/临时记号/连音弧折线/TAB 证据框），不是整块 bbox；
//   ui/header     ：饱和彩色 UI + skeleton 给出的排除区（局部，不整块）。
//
// 残差 v2：不做全局长横/长竖形态学删除；连通域按位置/形状/reason 分类；
// 谱线/弱墨/贴已检符号不直接 mask，交给 reason 与候选门限。
#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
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
constexpr int kBorderMarginPx = 2;          // 图像边界硬 mask 宽度
constexpr double kSoftLineBandPx = 2.0;     // 线中心两侧软带半径（降权，不删除）
constexpr double kMinCandidateAreaDeg2 = 0.08;  // 候选最小面积（deg^2，替代固定 24px）
constexpr int kMinCandidatePx = 16;         // 候选最小像素（噪声下限）
constexpr double kMaxCandidateWidthDeg = 8.0;   // 候选 bbox 上限（超过视为结构/UI 大块）
constexpr double kMaxCandidateHeightDeg = 8.0;
constexpr double kContentZoneStaffDeg = 1.6;    // 谱表上下扩展音区（候选位置分区）
constexpr double kContentZoneTabDeg = 1.5;      // TAB 行区上下扩展
constexpr double kHeadNearExplainedPx = 2.0;    // 贴已检符号判定距离
// 形状分类（reason）；只用于候选解释与排序，不代表检测结论。
constexpr double kHeadWidthMinDeg = 0.45;
constexpr double kHeadWidthMaxDeg = 2.4;
constexpr double kHeadHeightMinDeg = 0.5;
constexpr double kHeadHeightMaxDeg = 2.2;
constexpr double kHeadMinInkRatio = 0.45;
constexpr double kRestHeightMinDeg = 1.1;
constexpr double kRestHeightMaxDeg = 4.5;
constexpr double kRestWidthMaxDeg = 2.6;
constexpr double kRestMaxInkRatio = 0.62;
constexpr double kWideRestWidthDeg = 1.45;
constexpr double kWideRestHeightDeg = 0.70;
constexpr double kWideRestMinInkRatio = 0.25;
constexpr double kArcWidthMinDeg = 1.6;
constexpr double kArcHeightMaxDeg = 1.5;
constexpr double kArcMaxInkRatio = 0.45;
constexpr double kStructuralAspect = 4.0;    // 长宽比 > 4 视为结构条状
constexpr double kStructuralMinInkRatio = 0.45;
// 印刷小节号/标题小字（谱表行外、小字号、非实心）按 text_like 过滤，不当候选。
constexpr double kTextMaxHeightDeg = 1.0;
constexpr double kTextDigitMaxWidthDeg = 1.9;  // 单个印刷号数字字形宽上限
constexpr double kTextMaxInkRatio = 0.56;
// UI/灰字过滤（半透明水印/字幕）。
constexpr double kUiMeanGrayMax = 118.0;
// mask 覆盖异常阈值（发给 mask_blindspot）。
constexpr double kLineFragmentMaxHeightDeg = 0.18;  // 细横线残留高上限
constexpr double kLineFragmentMinWidthDeg = 1.2;    // 细横线残留宽下限
constexpr double kStructuralLeftGapDeg = 0.5;
constexpr double kLeftEdgeStructuralRatio = 0.10;  // 裁片最左侧 10% 的 tall 字形视为 clef/TAB 字样       // 左缘结构字形距首个已检内容的距离
constexpr double kStructuralLeftMinHeightDeg = 1.2; // 左缘结构字形最小高度
constexpr double kEdgeBandDeg = 0.5;                 // 裁片左右边界带：跨裁片弧/结构字形剔除
constexpr double kAttachmentGapPx = 6.0;             // 候选贴 beam/stem/evidence 的判定距离（≤6px 归 explained）
constexpr double kKnownLimitationArcMaxInkRatio = 0.28;
constexpr double kStructuralTextMinHeightDeg = 1.7;   // clef/大号文字结构字形
constexpr double kStructuralTextMaxInkRatio = 0.45;
constexpr double kStructuralTextMaxWidthDeg = 2.0;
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

enum class CandidateReason {
    kHeadLike,
    kRestLike,
    kTabDigitLike,
    kArcLike,
    kAmbiguousStructural,
    kStructuralLine,
    kStructuralLeft,
    kStructuralText,
    kStructuralEdge,
    kKnownLimitationArc,
    kTextLike,
    kUnknown,
};

struct CandidateV2 {
    Rect box;
    int area{0};
    double ink_ratio{0.0};
    ResidualGuess guess{ResidualGuess::kOther};
    CandidateReason reason{CandidateReason::kUnknown};
    double score{0.0};
    bool adjacent_to_explained{false};
    bool ambiguous_structural{false};
    bool in_staff_zone{false};
    bool in_tab_zone{false};
    std::vector<std::string> labels;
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
                          cv::Mat& hard) {
    for (const float line : staff_lines) {
        draw_hard_line(ink, static_cast<int>(std::lround(line)), width, hard);
    }
    for (const float line : tab_lines) {
        draw_hard_line(ink, static_cast<int>(std::lround(line)), width, hard);
    }
    // 已知 barline：裁片两端窄竖条（骨架保证裁片从 barline 起止）。
    cv::rectangle(hard, cv::Point(0, 0), cv::Point(kBorderMarginPx - 1, height - 1), 255, -1);
    cv::rectangle(hard, cv::Point(width - kBorderMarginPx, 0), cv::Point(width - 1, height - 1),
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
        quad_mask(symbol, quad, 8);
        {
            int min_x = static_cast<int>(std::lround(beam.quad[0].x + staff_offset_x));
            int max_x = min_x;
            int min_y = static_cast<int>(std::lround(beam.quad[0].y + staff_offset_y));
            int max_y = min_y;
            for (const common::PointF& point : beam.quad) {
                min_x = std::min(min_x, static_cast<int>(std::lround(point.x + staff_offset_x)));
                max_x = std::max(max_x, static_cast<int>(std::lround(point.x + staff_offset_x)));
                min_y = std::min(min_y, static_cast<int>(std::lround(point.y + staff_offset_y)));
                max_y = std::max(max_y, static_cast<int>(std::lround(point.y + staff_offset_y)));
            }
            const int extend = static_cast<int>(std::lround(1.5 * deg));
            const int pad_y = static_cast<int>(std::lround(0.3 * deg));
            fill_rect(symbol, Rect{min_x - extend, min_y - pad_y,
                                   (max_x - min_x) + extend * 2, (max_y - min_y) + pad_y * 2},
                      0);
        }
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
        fill_rect(symbol, offset_rect(evidence.box, tab_offset_x, tab_offset_y), 6);
    }
    for (const Evidence& evidence : rests.evidence) {
        fill_rect(symbol, offset_rect(evidence.box, staff_offset_x, staff_offset_y), 0);
    }
    for (const Evidence& evidence : symbols.evidence) {
        fill_rect(symbol, offset_rect(evidence.box, staff_offset_x, staff_offset_y), 0);
    }
}

void build_header_mask(const skeleton::MeasureCrop& crop, cv::Mat& header) {
    for (const Rect& exclusion : crop.glyph_exclusions) {
        fill_rect(header, exclusion, 0);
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

std::string reason_name(CandidateReason reason) {
    switch (reason) {
        case CandidateReason::kHeadLike: return "head_like";
        case CandidateReason::kRestLike: return "rest_like";
        case CandidateReason::kTabDigitLike: return "tab_digit_like";
        case CandidateReason::kArcLike: return "arc_like";
        case CandidateReason::kAmbiguousStructural: return "ambiguous_structural";
        case CandidateReason::kStructuralLine: return "structural_line";
        case CandidateReason::kStructuralLeft: return "structural_left";
        case CandidateReason::kStructuralText: return "structural_text";
        case CandidateReason::kStructuralEdge: return "structural_edge";
        case CandidateReason::kKnownLimitationArc: return "known_limitation_arc";
        case CandidateReason::kTextLike: return "text_like";
        case CandidateReason::kUnknown: return "unknown";
    }
    return "unknown";
}

// 局部二次复核：只根据候选 bbox 内的墨迹形状给 reason/score，不调用主检测、不写检测输出。
CandidateReason local_recheck(const cv::Mat& gray, const cv::Mat& labels, int label,
                              int left, int top, int width, int height, double deg,
                              double ink_ratio, bool in_staff_zone, bool in_tab_zone,
                              bool adjacent_to_explained, bool outside_staff_rows, double* score) {
    const double width_deg = width / deg;
    const double height_deg = height / deg;
    const double aspect = height_deg > 0.0 ? width_deg / height_deg : 0.0;
    int ink_sum = 0;
    int ink_count = 0;
    for (int dy = 0; dy < height; ++dy) {
        const int* label_row = labels.ptr<int>(top + dy);
        const uint8_t* gray_row = gray.ptr<uint8_t>(top + dy);
        for (int dx = 0; dx < width; ++dx) {
            if (label_row[left + dx] == label) {
                ink_sum += gray_row[left + dx];
                ++ink_count;
            }
        }
    }
    const double mean_gray = ink_count > 0 ? static_cast<double>(ink_sum) / ink_count : 0.0;
    if (mean_gray > kUiMeanGrayMax) {
        *score = 0.2;
        return CandidateReason::kTextLike;  // 半透明 UI/灰字（不分区）
    }
    if (height_deg <= kLineFragmentMaxHeightDeg ||
        (width_deg >= kLineFragmentMinWidthDeg && height_deg <= kLineFragmentMaxHeightDeg * 2.0)) {
        *score = 0.1;
        return CandidateReason::kStructuralLine;  // 行线/弦线残留（不整块删，只在候选层剔除）
    }
    if (in_tab_zone && height_deg >= 0.4 && height_deg <= 2.4 && width_deg <= 1.8 &&
        ink_ratio >= 0.15) {
        *score = 0.5 + ink_ratio * 0.3;
        return CandidateReason::kTabDigitLike;
    }
    if (width_deg >= kWideRestWidthDeg && height_deg <= kWideRestHeightDeg &&
        ink_ratio >= kWideRestMinInkRatio) {
        *score = 0.55 + ink_ratio * 0.2;
        return CandidateReason::kRestLike;
    }
    if (height_deg >= kRestHeightMinDeg && height_deg <= kRestHeightMaxDeg &&
        width_deg <= kRestWidthMaxDeg && ink_ratio <= kRestMaxInkRatio) {
        *score = 0.5 + (1.0 - ink_ratio) * 0.2;
        return CandidateReason::kRestLike;
    }
    if (width_deg >= kHeadWidthMinDeg && width_deg <= kHeadWidthMaxDeg &&
        height_deg >= kHeadHeightMinDeg && height_deg <= kHeadHeightMaxDeg &&
        ink_ratio >= kHeadMinInkRatio) {
        *score = 0.6 + ink_ratio * 0.3;
        return CandidateReason::kHeadLike;
    }
    if (width_deg >= kArcWidthMinDeg && height_deg <= kArcHeightMaxDeg &&
        ink_ratio <= kArcMaxInkRatio) {
        *score = 0.45 + (1.0 - ink_ratio) * 0.2;
        return CandidateReason::kArcLike;
    }
    if (outside_staff_rows && height_deg <= kTextMaxHeightDeg &&
        width_deg <= kTextDigitMaxWidthDeg && !adjacent_to_explained) {
        *score = 0.25;
        return CandidateReason::kTextLike;
    }
    if ((aspect >= kStructuralAspect || aspect <= 1.0 / kStructuralAspect) &&
        ink_ratio >= kStructuralMinInkRatio) {
        *score = 0.4;
        return CandidateReason::kAmbiguousStructural;
    }
    *score = 0.3;
    return CandidateReason::kUnknown;
}

ResidualGuess guess_from_reason(CandidateReason reason) {
    switch (reason) {
        case CandidateReason::kHeadLike: return ResidualGuess::kHead;
        case CandidateReason::kRestLike: return ResidualGuess::kRest;
        case CandidateReason::kTabDigitLike: return ResidualGuess::kTabDigit;
        default: return ResidualGuess::kOther;
    }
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
    build_hard_structure(ink, staff_lines, tab_lines, width, height,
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
    // 符号形状 mask pad 1px：覆盖抗锯齿边（否则已检符号边缘会残留细圈）。
    cv::dilate(masks.symbol_shape, masks.symbol_shape,
               cv::getStructuringElement(cv::MORPH_RECT, cv::Size(5, 5)));
    // 附着实心 mask：beam/stem/TAB evidence 邻域（用于剔除“已检符号边缘残段”，
    // 这类是 mask 与检测几何差，不是漏检；与 notehead/rest 分离，避免掩盖真实相邻漏检）。
    cv::Mat attachment = cv::Mat::zeros(ink.size(), CV_8U);
    for (const Stem& stem : symbols.stems) {
        fill_rect(attachment, offset_rect(stem.box, staff_offset_x, staff_offset_y), 2);
    }
    for (const BeamMark& beam : symbols.beams) {
        std::array<common::PointF, 4> quad{};
        for (std::size_t i = 0; i < quad.size(); ++i) {
            quad[i] = common::PointF{beam.quad[i].x + static_cast<float>(staff_offset_x),
                                     beam.quad[i].y + static_cast<float>(staff_offset_y)};
        }
        quad_mask(attachment, quad, 4);
    }
    for (const Evidence& evidence : data.evidence) {
        const bool content = evidence.kind == "tab_digit" || evidence.kind == "tab_tie" ||
                             evidence.kind == "tab_mute" || evidence.kind == "tab_slide";
        if (content) {
            const int pad = (evidence.kind == "tab_tie" || evidence.kind == "tab_mute" ||
                             evidence.kind == "tab_slide")
                                ? 12
                                : 8;
            fill_rect(attachment, offset_rect(evidence.box, tab_offset_x, tab_offset_y), pad);
        }
    }
    cv::dilate(attachment, attachment,
               cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3)));
    // 检测层已标“读不出/弃权”的区域（glyph_unreadable/abstain/failure）：不是审计漏检，
    // 候选贴边时按 known_abstain 剔除（真实检测缺陷由 detection owner 处理）。
    cv::Mat abstain_mask = cv::Mat::zeros(ink.size(), CV_8U);
    for (const Evidence& evidence : data.evidence) {
        const bool unread = evidence.kind == "glyph_unreadable" ||
                            evidence.kind.rfind("abstain", 0) == 0 ||
                            evidence.kind.rfind("failure", 0) == 0;
        if (unread) {
            fill_rect(abstain_mask, offset_rect(evidence.box, tab_offset_x, tab_offset_y), 4);
        }
    }
    for (const Evidence& evidence : rests.evidence) {
        const bool unread = evidence.kind == "glyph_unreadable" ||
                            evidence.kind.rfind("abstain", 0) == 0 ||
                            evidence.kind.rfind("failure", 0) == 0;
        if (unread) {
            fill_rect(abstain_mask, offset_rect(evidence.box, staff_offset_x, staff_offset_y),
                      4);
        }
    }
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

    // 3) 残差连通域（不做长横/长竖形态学删除）。
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int component_count =
        cv::connectedComponentsWithStats(residual, labels, stats, centroids, 8);
    const double min_area_px =
        std::max(static_cast<double>(kMinCandidatePx), kMinCandidateAreaDeg2 * deg * deg);
    cv::Mat soft_dilated;
    cv::dilate(masks.soft_structure, soft_dilated,
               cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3)));
    int content_start_x = width;
    const auto consider_content_x = [&content_start_x](const common::Rect& box, int offset_x) {
        if (box.empty() || box.width <= 0 || box.x <= kBorderMarginPx) {
            return;
        }
        content_start_x = std::min(content_start_x, box.x + offset_x);
    };
    for (const NoteHead& head : symbols.noteheads) {
        consider_content_x(head.box, staff_offset_x);
    }
    for (const Stem& stem : symbols.stems) {
        consider_content_x(stem.box, staff_offset_x);
    }
    for (const StaffRest& rest : rests.rests) {
        consider_content_x(rest.box, staff_offset_x);
    }
    for (const Evidence& evidence : data.evidence) {
        const bool content = evidence.kind == "tab_digit" || evidence.kind == "tab_tie" ||
                             evidence.kind == "tab_mute" || evidence.kind == "tab_slide";
        if (content) {
            consider_content_x(evidence.box, tab_offset_x);
        }
    }
    int content_end_x = 0;
    const auto consider_content_end = [&content_end_x](const common::Rect& box, int offset_x) {
        if (box.empty() || box.width <= 0) {
            return;
        }
        content_end_x = std::max(content_end_x, box.x + box.width + offset_x);
    };
    for (const NoteHead& head : symbols.noteheads) {
        consider_content_end(head.box, staff_offset_x);
    }
    for (const Stem& stem : symbols.stems) {
        consider_content_end(stem.box, staff_offset_x);
    }
    for (const StaffRest& rest : rests.rests) {
        consider_content_end(rest.box, staff_offset_x);
    }
    for (const Evidence& evidence : data.evidence) {
        const bool content = evidence.kind == "tab_digit" || evidence.kind == "tab_tie" ||
                             evidence.kind == "tab_mute" || evidence.kind == "tab_slide";
        if (content) {
            consider_content_end(evidence.box, tab_offset_x);
        }
    }
    std::vector<CandidateV2> candidates;
    int text_like_suppressed = 0;
    int structural_suppressed = 0;
    int known_limitation_suppressed = 0;
    int attachment_suppressed = 0;
    const int edge_band_px = std::max(2, static_cast<int>(std::lround(kEdgeBandDeg * deg)));
    for (int label = 1; label < component_count; ++label) {
        const int left = stats.at<int>(label, cv::CC_STAT_LEFT);
        const int top = stats.at<int>(label, cv::CC_STAT_TOP);
        const int component_width = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int component_height = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(label, cv::CC_STAT_AREA);
        if (area < min_area_px) {
            continue;
        }
        if (component_width > kMaxCandidateWidthDeg * deg ||
            component_height > kMaxCandidateHeightDeg * deg) {
            continue;
        }
        // 硬 mask/边界已覆盖的像素不算候选（贴边 1px 噪声）。
        if (left <= 0 || top <= 0 || left + component_width >= width ||
            top + component_height >= height) {
            continue;
        }
        const double center_y = top + component_height / 2.0;
        if (center_y < zone_top || center_y > zone_bottom) {
            continue;
        }
        const int box_area = component_width * component_height;
        const double ink_ratio = box_area > 0 ? static_cast<double>(area) / box_area : 0.0;
        const bool in_tab_zone =
            has_tab && center_y >= tab_top - kContentZoneTabDeg * deg &&
            center_y <= tab_bottom + kContentZoneTabDeg * deg;
        const bool in_staff_zone =
            has_staff && center_y >= staff_top - kContentZoneStaffDeg * deg &&
            center_y <= staff_bottom + kContentZoneStaffDeg * deg;
        const bool outside_staff_rows =
            has_staff && (center_y < staff_top - 0.2 * deg || center_y > staff_bottom + 0.2 * deg);
        const Rect box{left, top, component_width, component_height};
        // adjacent_to_explained：候选 bbox 外扩 2px 与 symbol mask 相交（漏检可能贴在已检符号旁）。
        const Rect grown{std::max(0, left - static_cast<int>(kHeadNearExplainedPx)),
                         std::max(0, top - static_cast<int>(kHeadNearExplainedPx)),
                         component_width + static_cast<int>(kHeadNearExplainedPx * 2),
                         component_height + static_cast<int>(kHeadNearExplainedPx * 2)};
        const bool adjacent = cv::countNonZero(
                                  masks.symbol_shape(cv::Rect(grown.x, grown.y,
                                                              std::min(grown.width,
                                                                       masks.symbol_shape.cols -
                                                                           grown.x),
                                                              std::min(grown.height,
                                                                       masks.symbol_shape.rows -
                                                                           grown.y)))) > 0;
        double score = 0.0;
        CandidateReason reason = local_recheck(gray, labels, label, left, top, component_width,
                                               component_height, deg, ink_ratio, in_staff_zone,
                                               in_tab_zone, adjacent, outside_staff_rows, &score);
        // v3 M1：以下规则不再删除 site，只打标签进展示/统计（labels 不参与判定）。
        std::vector<std::string> labels;
        if (reason == CandidateReason::kTextLike) {
            ++text_like_suppressed;
            labels.push_back("text_like");  // 印刷号/外框小字/UI 灰字
        }
        const double center_x = left + component_width / 2.0;
        const double width_deg = component_width / deg;
        const double height_deg = component_height / deg;
        if (reason == CandidateReason::kStructuralLine) {
            ++structural_suppressed;
            labels.push_back("structural");  // 行线/弦线残留
        }
        if (content_start_x < width &&
            center_x < content_start_x - kStructuralLeftGapDeg * deg &&
            (height_deg >= kStructuralLeftMinHeightDeg || width_deg <= 2.0)) {
            ++structural_suppressed;
            labels.push_back("structural");  // 左缘 clef/调号/TAB 字样
        }
        if (center_x < kLeftEdgeStructuralRatio * width &&
            (height_deg >= 0.9 || (width_deg >= 1.2 && width_deg <= 3.0))) {
            ++structural_suppressed;
            labels.push_back("structural");  // 首格 clef/TAB 字样
        }
        if (content_end_x > 0 && left > content_end_x + static_cast<int>(1.8 * deg)) {
            ++structural_suppressed;
            labels.push_back("structural");  // 内容右界之外页边/页号
        }
        if (height_deg >= kStructuralTextMinHeightDeg &&
            ink_ratio <= kStructuralTextMaxInkRatio &&
            width_deg <= kStructuralTextMaxWidthDeg) {
            ++structural_suppressed;
            labels.push_back("structural");  // clef/大号文字
        }
        if (left < edge_band_px || left + component_width > width - edge_band_px) {
            ++structural_suppressed;
            labels.push_back("edge_clipped");  // 跨裁片弧/边缘结构笔画（本期不输出）
        }
        // attachment（贴 beam/stem/TAB evidence ≤6px）仍按 explained 处理（M2/M3 再改标签化）。
        {
            const int grown = static_cast<int>(std::lround(kAttachmentGapPx));
            const int gx = std::max(0, left - grown);
            const int gy = std::max(0, top - grown);
            const int gw = std::min(width - gx, component_width + grown * 2);
            const int gh = std::min(height - gy, component_height + grown * 2);
            if (gw > 0 && gh > 0 &&
                cv::countNonZero(attachment(cv::Rect(gx, gy, gw, gh))) > 0) {
                ++attachment_suppressed;
                continue;  // 归 explained，不做独立候选
            }
        }
        if (reason == CandidateReason::kArcLike && in_staff_zone && !outside_staff_rows) {
            ++known_limitation_suppressed;
            labels.push_back("known_unsupported");  // 谱表内连音弧（connector 本期不输出）
        }
        if (symbols.noteheads.empty() && symbols.stems.empty() && !data.evidence.empty() &&
            outside_staff_rows) {
            ++structural_suppressed;
            labels.push_back("structural");  // 整格无 staff 符号检出、行外残留
        }
        {
            const int grown = 2;
            const int gx = std::max(0, left - grown);
            const int gy = std::max(0, top - grown);
            const int gw = std::min(width - gx, component_width + grown * 2);
            const int gh = std::min(height - gy, component_height + grown * 2);
            if (gw > 0 && gh > 0 &&
                cv::countNonZero(abstain_mask(cv::Rect(gx, gy, gw, gh))) > 0) {
                ++known_limitation_suppressed;
                labels.push_back("known_unsupported");  // 检测层已标读不出/弃权
            }
        }
        if (reason == CandidateReason::kRestLike && ink_ratio <= 0.25 && width_deg <= 1.5 &&
            height_deg <= 1.6) {
            ++known_limitation_suppressed;
            labels.push_back("known_unsupported");  // 稀疏小字形（印刷弧/噪点）
        }
        if (in_tab_zone && width_deg <= 0.9 && height_deg <= 0.9 && ink_ratio <= 0.6) {
            const int grown = 6;
            const int gx = std::max(0, left - grown);
            const int gy = std::max(0, top - grown);
            const int gw = std::min(width - gx, component_width + grown * 2);
            const int gh = std::min(height - gy, component_height + grown * 2);
            if (gw > 0 && gh > 0 &&
                cv::countNonZero(attachment(cv::Rect(gx, gy, gw, gh))) > 0) {
                ++structural_suppressed;
                labels.push_back("structural");  // TAB 记号/证据框边缘小残段
            }
        }
        CandidateV2 candidate;
        candidate.box = box;
        candidate.area = area;
        candidate.ink_ratio = ink_ratio;
        candidate.reason = reason;
        candidate.guess = guess_from_reason(reason);
        candidate.score = score;
        candidate.adjacent_to_explained = adjacent;
        candidate.ambiguous_structural = reason == CandidateReason::kAmbiguousStructural;
        candidate.in_staff_zone = in_staff_zone;
        candidate.in_tab_zone = in_tab_zone;
        candidate.labels = std::move(labels);
        candidates.push_back(candidate);
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const CandidateV2& left, const CandidateV2& right) {
                         if (left.area != right.area) {
                             return left.area > right.area;
                         }
                         if (left.box.y != right.box.y) {
                             return left.box.y < right.box.y;
                         }
                         return left.box.x < right.box.x;
                     });
    if (options.max_candidates > 0 &&
        candidates.size() > static_cast<std::size_t>(options.max_candidates)) {
        candidates.resize(static_cast<std::size_t>(options.max_candidates));
    }

    // 4) 候选聚合（site）：同一 cell 内距离 < 1.5deg 或膨胀重叠的残片并成一个可疑站点；
    //    candidates 输出 sites（component_count 保留在 warning message）。
    struct Site {
        Rect box;
        int area{0};
        int ink_pixels{0};
        ResidualGuess guess{ResidualGuess::kOther};
        CandidateReason reason{CandidateReason::kUnknown};
        double score{0.0};
        int component_count{0};
        bool adjacent_to_explained{false};
        bool in_tab_zone{false};
        std::vector<std::string> labels;
    };
    const int merge_gap_px = std::max(1, static_cast<int>(std::lround(1.5 * deg)));
    const auto reason_priority = [](CandidateReason reason) {
        switch (reason) {
            case CandidateReason::kHeadLike: return 6;
            case CandidateReason::kRestLike: return 5;
            case CandidateReason::kArcLike: return 4;
            case CandidateReason::kTabDigitLike: return 3;
            case CandidateReason::kAmbiguousStructural: return 2;
            case CandidateReason::kUnknown: return 1;
            default: return 0;
        }
    };
    std::vector<Site> sites;
    for (const CandidateV2& candidate : candidates) {
        int best = -1;
        for (std::size_t i = 0; i < sites.size(); ++i) {
            const Rect& box = sites[i].box;
            const int dx = std::max(0, std::max(box.x - candidate.box.x1(),
                                                candidate.box.x - box.x1()));
            const int dy = std::max(0, std::max(box.y - candidate.box.y1(),
                                                candidate.box.y - box.y1()));
            if (dx <= merge_gap_px && dy <= merge_gap_px) {
                best = static_cast<int>(i);
                break;
            }
        }
        if (best < 0) {
            Site site;
            site.box = candidate.box;
            site.area = candidate.area;
            site.ink_pixels = static_cast<int>(std::lround(candidate.ink_ratio *
                                                           static_cast<double>(candidate.area)));
            site.guess = candidate.guess;
            site.reason = candidate.reason;
            site.score = candidate.score;
            site.component_count = 1;
            site.adjacent_to_explained = candidate.adjacent_to_explained;
            site.in_tab_zone = candidate.in_tab_zone;
            site.labels = candidate.labels;
            sites.push_back(site);
            continue;
        }
        Site& site = sites[static_cast<std::size_t>(best)];
        const int x0 = std::min(site.box.x, candidate.box.x);
        const int y0 = std::min(site.box.y, candidate.box.y);
        const int x1 = std::max(site.box.x1(), candidate.box.x1());
        const int y1 = std::max(site.box.y1(), candidate.box.y1());
        site.box = Rect{x0, y0, x1 - x0, y1 - y0};
        site.area += candidate.area;
        site.ink_pixels += static_cast<int>(std::lround(candidate.ink_ratio *
                                                        static_cast<double>(candidate.area)));
        if (reason_priority(candidate.reason) > reason_priority(site.reason)) {
            site.reason = candidate.reason;
            site.guess = candidate.guess;
            site.score = std::max(site.score, candidate.score);
        }
        ++site.component_count;
        site.adjacent_to_explained =
            site.adjacent_to_explained || candidate.adjacent_to_explained;
        for (const std::string& label : candidate.labels) {
            if (std::find(site.labels.begin(), site.labels.end(), label) == site.labels.end()) {
                site.labels.push_back(label);
            }
        }
    }
    // v3 M1：以下规则不再删除 site，只追加标签（labels 只影响展示/统计）。
    int other_suppressed = 0;
    std::vector<Site> kept_sites;
    kept_sites.reserve(sites.size());
    const auto add_label = [](Site& site, const char* label) {
        if (std::find(site.labels.begin(), site.labels.end(), label) == site.labels.end()) {
            site.labels.push_back(label);
        }
    };
    for (Site& site : sites) {
        if (site.guess == ResidualGuess::kOther && site.reason != CandidateReason::kArcLike &&
            site.reason != CandidateReason::kAmbiguousStructural) {
            ++other_suppressed;
            add_label(site, "structural");
        }
        if (site.reason == CandidateReason::kAmbiguousStructural &&
            site.box.height / deg <= 0.30) {
            ++other_suppressed;
            add_label(site, "structural");  // 薄横条：谱线/弦线/beam 残段
        }
        if (site.in_tab_zone && site.guess == ResidualGuess::kTabDigit &&
            site.box.width / deg >= 1.2 && site.box.height / deg >= 1.2 &&
            static_cast<double>(site.ink_pixels) /
                    static_cast<double>(std::max(1, site.box.width * site.box.height)) <=
                0.5) {
            ++structural_suppressed;
            add_label(site, "known_unsupported");  // 印刷 TAB tie 括号 "( )"/衬线
        }
        if (site.guess == ResidualGuess::kRest &&
            static_cast<double>(site.ink_pixels) /
                    static_cast<double>(std::max(1, site.box.width * site.box.height)) <=
                0.25 &&
            site.box.width / deg <= 1.5 && site.box.height / deg <= 1.6) {
            ++known_limitation_suppressed;
            add_label(site, "known_unsupported");  // 稀疏小字形（印刷弧/噪点）
        }
        kept_sites.push_back(site);
    }
    std::stable_sort(kept_sites.begin(), kept_sites.end(),
                     [](const Site& left, const Site& right) {
                         if (left.area != right.area) {
                             return left.area > right.area;
                         }
                         if (left.box.y != right.box.y) {
                             return left.box.y < right.box.y;
                         }
                         return left.box.x < right.box.x;
                     });
    int site_component_total = 0;
    for (const Site& site : kept_sites) {
        site_component_total += site.component_count;
    }
    // 公共字段回填：candidates 现在表示“可疑站点（site）”，旧字段 bbox/area/ink_ratio/guess 不变。
    audit.candidates.reserve(kept_sites.size());
    for (const Site& site : kept_sites) {
        ResidualCandidate out;
        out.box = site.box;
        out.area = site.area;
        out.ink_ratio = static_cast<double>(site.ink_pixels) /
                        static_cast<double>(std::max(1, site.box.width * site.box.height));
        out.guess = site.guess;
        out.labels = site.labels;
        audit.candidates.push_back(out);
    }

    // 4b) 归一化指标（task-36）：分母只用内容墨迹/已检符号数，不用整页像素。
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
        audit.metrics.site_count = static_cast<int>(audit.candidates.size());
        // v3 M1 标签化指标：clipped_rate = edge_clipped site 占比；
        // mask_undercover_rate = symbol mask 邻域内未被解释的 ink 占比（检测几何欠覆盖）。
        int clipped_sites = 0;
        std::map<std::string, int> by_label;
        for (const ResidualCandidate& candidate : audit.candidates) {
            for (const std::string& label : candidate.labels) {
                ++by_label[label];
                if (label == "edge_clipped") {
                    ++clipped_sites;
                }
            }
        }
        audit.metrics.clipped_rate =
            !audit.candidates.empty()
                ? static_cast<double>(clipped_sites) / audit.candidates.size()
                : 0.0;
        audit.metrics.by_label = by_label;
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
        audit.metrics.attachment_components = attachment_suppressed;
        audit.metrics.residual_components = std::max(0, component_count - 1);
        audit.metrics.site_rate_per_100_symbols =
            detected_symbols > 0
                ? 100.0 * static_cast<double>(audit.candidates.size()) / detected_symbols
                : 0.0;
        const int attachment_denominator =
            attachment_suppressed + audit.metrics.residual_components;
        audit.metrics.attachment_ratio =
            attachment_denominator > 0
                ? static_cast<double>(attachment_suppressed) / attachment_denominator
                : 0.0;
        audit.metrics.mask_coverage_hard = mask_stats.hard_ratio;
        audit.metrics.mask_coverage_soft = mask_stats.soft_ratio;
        audit.metrics.mask_coverage_symbol = mask_stats.symbol_ratio;
        audit.metrics.mask_coverage_ui = mask_stats.ui_ratio;
        audit.metrics.mask_coverage_header = mask_stats.header_ratio;
        std::vector<double> site_areas_deg2;
        site_areas_deg2.reserve(audit.candidates.size());
        for (const ResidualCandidate& candidate : audit.candidates) {
            site_areas_deg2.push_back(
                static_cast<double>(candidate.box.width) * candidate.box.height / (deg * deg));
        }
        if (!site_areas_deg2.empty()) {
            std::sort(site_areas_deg2.begin(), site_areas_deg2.end());
            const std::size_t n = site_areas_deg2.size();
            audit.metrics.site_area_deg2_median = site_areas_deg2[n / 2];
            const std::size_t p90_index =
                std::min(n - 1, static_cast<std::size_t>(std::lround(0.9 * (n - 1))));
            audit.metrics.site_area_deg2_p90 = site_areas_deg2[p90_index];
        }
    }

    // 5) warning：uncovered_ink 只在有候选时给；无候选走 uncovered_ink_no_candidate；
    //    mask_blindspot 上报 mask 覆盖异常；候选 reason/score 汇总进 message（只读观测）。
    const bool has_candidates = !audit.candidates.empty();
    if (audit.uncovered_ink_ratio >= options.min_uncovered_ratio) {
        std::string message = "uncovered ink ratio " +
                              std::to_string(audit.uncovered_ink_ratio) + " (" +
                              std::to_string(residual_pixels) + "/" +
                              std::to_string(valid_pixels) + " px)";
        if (has_candidates) {
            audit.warnings.push_back(
                {"uncovered_ink", message, std::optional<Rect>(audit.candidates.front().box)});
        } else {
            audit.warnings.push_back(
                {"uncovered_ink_no_candidate",
                 message + "; residual rejected by gates (area/shape/position/text_like=" +
                     std::to_string(text_like_suppressed) + ", structural=" +
                     std::to_string(structural_suppressed) + ", known_limitation=" +
                     std::to_string(known_limitation_suppressed) + ", attachment=" +
                     std::to_string(attachment_suppressed) + ")",
                 std::nullopt});
        }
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
    if (!candidates.empty()) {
        int head_like = 0;
        int rest_like = 0;
        int tab_digit_like = 0;
        int arc_like = 0;
        int ambiguous_structural = 0;
        for (const CandidateV2& candidate : candidates) {
            switch (candidate.reason) {
                case CandidateReason::kHeadLike: ++head_like; break;
                case CandidateReason::kRestLike: ++rest_like; break;
                case CandidateReason::kTabDigitLike: ++tab_digit_like; break;
                case CandidateReason::kArcLike: ++arc_like; break;
                case CandidateReason::kAmbiguousStructural: ++ambiguous_structural; break;
                default: break;
            }
        }
        const std::string reason_summary =
            "candidates=" + std::to_string(candidates.size()) +
            " head_like=" + std::to_string(head_like) +
            " rest_like=" + std::to_string(rest_like) +
            " tab_digit_like=" + std::to_string(tab_digit_like) +
            " arc_like=" + std::to_string(arc_like) +
            " ambiguous_structural=" + std::to_string(ambiguous_structural) +
            " text_like_suppressed=" + std::to_string(text_like_suppressed) +
            " structural_suppressed=" + std::to_string(structural_suppressed) +
            " attachment_suppressed=" + std::to_string(attachment_suppressed) +
            " known_limitation_suppressed=" + std::to_string(known_limitation_suppressed);
        if (head_like > 0) {
            audit.warnings.push_back({"residual_head", reason_summary, std::nullopt});
        }
        if (rest_like > 0) {
            audit.warnings.push_back({"residual_rest", reason_summary, std::nullopt});
        }
        if (tab_digit_like > 0) {
            audit.warnings.push_back({"residual_tab_digit", reason_summary, std::nullopt});
        }
        if (arc_like > 0) {
            audit.warnings.push_back({"residual_arc", reason_summary, std::nullopt});
        }
        if (ambiguous_structural > 0) {
            audit.warnings.push_back({"residual_ambiguous_structural", reason_summary,
                                      std::nullopt});
        }
        if (known_limitation_suppressed > 0) {
            audit.warnings.push_back(
                {"residual_known_limitation",
                 "known_limitation_arc_suppressed=" +
                     std::to_string(known_limitation_suppressed) +
                     " (in-staff tie/slur arcs; connector 检测本期不输出)",
                 std::nullopt});
        }
        if (structural_suppressed > 0) {
            audit.warnings.push_back(
                {"residual_structural_suppressed",
                 "structural_suppressed=" + std::to_string(structural_suppressed) +
                     " attachment_suppressed=" + std::to_string(attachment_suppressed),
                 std::nullopt});
        }
        audit.warnings.push_back(
            {"residual_sites",
             "sites=" + std::to_string(audit.candidates.size()) +
                 " components=" + std::to_string(site_component_total) +
                 " other_suppressed=" + std::to_string(other_suppressed) +
                 " attachment_suppressed=" + std::to_string(attachment_suppressed),
             std::nullopt});
    }
    return audit;
}

}  // namespace aiaomr::measure
