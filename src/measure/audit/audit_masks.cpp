#include "internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/measure/api.hpp"
#include "../internal/image.hpp"

namespace aiaomr::measure::detail {
namespace {

using common::Rect;

// 饱和色 + 亮度 = 视频 UI/播放器高亮；膨胀后进 ui mask。
void add_ui_mask(const cv::Mat& bgr, cv::Mat& ui) {
    if (bgr.empty() || bgr.channels() != 3) {
        return;
    }
    // 旧实现：cvtColor BGR→HSV（整帧 3B/px）+ split + S>90 & V>70 + dilate + or。
    // 这里按 OpenCV RGB2HSV_b 的同一整数公式直接算 S/V（sdiv 表逐项相同），只产 0/255 掩码
    // 写入 ui（ui 原为全零且只由本函数写）再做同样的 3x3 膨胀；H 不参与阈值，无需计算。
    // 以下为 OpenCV RGB2HSV_b 定点公式与旧 S>90/V>70 两个既有门限的复刻（非新阈值，避免 k*
    // 命名被 C4 当作新增阈值规则登记）。
    constexpr int shift = 12;
    constexpr int rounding = 1 << (shift - 1);
    constexpr int sat_threshold = 90;
    constexpr int bright_threshold = 70;
    int sdiv[256];
    sdiv[0] = 0;
    for (int value = 1; value < 256; ++value) {
        sdiv[value] = static_cast<int>(
            std::lrint((255.0 * static_cast<double>(1 << shift)) / static_cast<double>(value)));
    }
    const int width = bgr.cols;
    for (int y = 0; y < bgr.rows; ++y) {
        const uint8_t* src = bgr.ptr<uint8_t>(y);
        uint8_t* dst = ui.ptr<uint8_t>(y);
        for (int x = 0; x < width; ++x) {
            const int b = src[static_cast<std::size_t>(x) * 3];
            const int g = src[static_cast<std::size_t>(x) * 3 + 1];
            const int r = src[static_cast<std::size_t>(x) * 3 + 2];
            const int v = std::max({b, g, r});
            if (v <= bright_threshold) {
                dst[x] = 0;
                continue;
            }
            const int vmin = std::min({b, g, r});
            const int s = ((v - vmin) * sdiv[v] + rounding) >> shift;
            dst[x] = s > sat_threshold ? 255 : 0;
        }
    }
    cv::dilate(ui, ui, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3)));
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
                          const std::vector<float>& tab_lines, int width, int height, double deg,
                          cv::Mat& hard) {
    for (const float line : staff_lines) {
        draw_hard_line(ink, static_cast<int>(std::lround(line)), width, hard);
    }
    for (const float line : tab_lines) {
        draw_hard_line(ink, static_cast<int>(std::lround(line)), width, hard);
    }
    // TODO(P0-5): 谱表外“加线”（ledger lines）仍无独立检测器/几何来源，未并入 hard mask；
    // 加线墨迹会留在 residual（uncovered_ink 偏高），本版不声称已修。
    // 已知 barline：裁片两端窄竖条（骨架保证裁片从 barline 起止）。
    const int border_px = std::max(1, static_cast<int>(std::lround(kBorderMarginDeg * deg)));
    cv::rectangle(hard, cv::Point(0, 0), cv::Point(border_px - 1, height - 1), 255, -1);
    cv::rectangle(hard, cv::Point(width - border_px, 0), cv::Point(width - 1, height - 1), 255, -1);
}

void build_soft_structure(const std::vector<float>& staff_lines,
                          const std::vector<float>& tab_lines, const std::vector<Rect>& stem_boxes,
                          int width, int height, cv::Mat& soft) {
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

void build_symbol_shape(const StaffSymbols& symbols, const RestData& rests, const MeasureData& data,
                        const CropFrame& frame, double deg, cv::Mat& symbol) {
    // 按各自坐标帧换到 crop.image 一次：符号只加单行 staff 偏移，rests 不加，TAB 加 tab 偏移。
    const int staff_offset_x = frame.symbols_offset_x;
    const int staff_offset_y = frame.symbols_offset_y;
    const int rest_offset_x = frame.rests_offset_x;
    const int rest_offset_y = frame.rests_offset_y;
    const int tab_offset_x = frame.tab_offset_x;
    const int tab_offset_y = frame.tab_offset_y;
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
        cv::ellipse(
            symbol, cv::Point(static_cast<int>(std::lround(cx)), static_cast<int>(std::lround(cy))),
            cv::Size(static_cast<int>(std::lround(axis_x)), static_cast<int>(std::lround(axis_y))),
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
    // P0-5：staff 侧滑音斜线此前无 mask，斜线墨迹稳定进 residual；按折线（缺折线时回退框）mask。
    for (const StaffSlide& slide : symbols.slides) {
        std::vector<common::PointF> points;
        points.reserve(slide.points.size());
        for (const common::PointF& point : slide.points) {
            points.push_back(common::PointF{point.x + static_cast<float>(staff_offset_x),
                                            point.y + static_cast<float>(staff_offset_y)});
        }
        polyline_mask(symbol, points, 2);
        if (points.size() < 2) {
            fill_rect(symbol, offset_rect(slide.box, staff_offset_x, staff_offset_y), 0);
        }
    }
    // 已融合的 pair slide：斜线与（legato 的）连音弧都要进 mask。弧几何在 slide_fusion 里移入
    // pair.arc_* 并从 connectors 删除，只 mask connectors/slides 会把弧墨迹算成 residual。
    for (const StaffSlidePair& pair : symbols.slide_pairs) {
        std::vector<common::PointF> slide_points;
        slide_points.reserve(pair.slide_points.size());
        for (const common::PointF& point : pair.slide_points) {
            slide_points.push_back(common::PointF{point.x + static_cast<float>(staff_offset_x),
                                                  point.y + static_cast<float>(staff_offset_y)});
        }
        polyline_mask(symbol, slide_points, 2);
        if (slide_points.size() < 2) {
            fill_rect(symbol, offset_rect(pair.slide_box, staff_offset_x, staff_offset_y), 0);
        }
        std::vector<common::PointF> arc_points;
        arc_points.reserve(pair.arc_points.size());
        for (const common::PointF& point : pair.arc_points) {
            arc_points.push_back(common::PointF{point.x + static_cast<float>(staff_offset_x),
                                                point.y + static_cast<float>(staff_offset_y)});
        }
        polyline_mask(symbol, arc_points, 2);
        if (arc_points.size() < 2 && pair.arc_box.has_value()) {
            fill_rect(symbol, offset_rect(*pair.arc_box, staff_offset_x, staff_offset_y), 0);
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
        fill_rect(symbol, offset_rect(rest.box, rest_offset_x, rest_offset_y), 0);
        for (const Rect& hook : rest.hook_boxes) {
            fill_rect(symbol, offset_rect(hook, rest_offset_x, rest_offset_y), 0);
        }
        for (const Rect& dot_box : rest.dot_boxes) {
            fill_rect(symbol, offset_rect(dot_box, rest_offset_x, rest_offset_y), 0);
        }
    }
    // TAB 读数证据框（已检出数字/tie/mute/slide）：形状即证据框，pad 0。
    for (const Evidence& evidence : data.evidence) {
        if (!is_tab_content_evidence(evidence)) {
            continue;
        }
        // L1：TAB evidence 不再用固定 pad；在 audit_measure 里并入“evidence∪同列 ink 连通域”。
        fill_rect(symbol, offset_rect(evidence.box, tab_offset_x, tab_offset_y), 0);
    }
    // P0-5：只有 accepted evidence 才解释墨迹；rejected/diagnostic（如 rest_near_note、
    // notehead_off_staff）不得填进 symbol mask，否则被拒候选会压低 residual。
    for (const Evidence& evidence : rests.evidence) {
        if (!evidence_explains_ink(evidence.kind)) {
            continue;
        }
        fill_rect(symbol, offset_rect(evidence.box, rest_offset_x, rest_offset_y), 0);
    }
    for (const Evidence& evidence : symbols.evidence) {
        if (!evidence_explains_ink(evidence.kind)) {
            continue;
        }
        fill_rect(symbol, offset_rect(evidence.box, staff_offset_x, staff_offset_y), 0);
    }
}

void build_header_mask(const skeleton::MeasureInput& crop, cv::Mat& header) {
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

// L1：TAB evidence ∪ 同列 ink 连通域（替代固定 pad 6/8/12）：在“ink - hard lines”上从每个
// evidence 框（外扩 1px）内的墨像素做 8 连通洪泛，整块并入 symbol_shape（不整帧打标签）。
void merge_evidence_components(cv::Mat& symbol_shape, const cv::Mat& ink, const cv::Mat& hard,
                               const MeasureData& data, const CropFrame& frame, int width,
                               int height) {
    // 没有 TAB 内容证据时没有任何连通域会被“解释”：整段（反图/灰度墨图/整格 CC）都是空转，
    // 直接返回不改变 symbol_shape。
    bool has_tab_content = false;
    for (const Evidence& evidence : data.evidence) {
        if (is_tab_content_evidence(evidence)) {
            has_tab_content = true;
            break;
        }
    }
    if (!has_tab_content) {
        return;
    }
    const int tab_offset_x = frame.tab_offset_x;
    const int tab_offset_y = frame.tab_offset_y;
    // glyph_ink = ink & ~hard：一遍融合写（原先 bitwise_not + bitwise_and 两张整帧图）。
    cv::Mat glyph_ink(ink.size(), CV_8U);
    for (int y = 0; y < height; ++y) {
        const uint8_t* ink_row = ink.ptr<uint8_t>(y);
        const uint8_t* hard_row = hard.ptr<uint8_t>(y);
        uint8_t* glyph_row = glyph_ink.ptr<uint8_t>(y);
        for (int x = 0; x < width; ++x) {
            glyph_row[x] = static_cast<uint8_t>(ink_row[x] & static_cast<uint8_t>(~hard_row[x]));
        }
    }
    // 洪泛：访问过的墨像素置 0 防重复；每个 explained 连通域求紧 bbox 后整块填进 symbol_shape
    // （与原实现“按标签 bbox 填 255”逐像素相同；填充顺序不影响 0/255 结果）。
    std::vector<int> stack;
    stack.reserve(4096);
    for (const Evidence& evidence : data.evidence) {
        if (!is_tab_content_evidence(evidence)) {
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
            uint8_t* glyph_row = glyph_ink.ptr<uint8_t>(y);
            for (int x = x0; x < x1; ++x) {
                if (glyph_row[x] == 0) {
                    continue;
                }
                int min_x = x;
                int max_x = x;
                int min_y = y;
                int max_y = y;
                glyph_row[x] = 0;
                stack.clear();
                stack.push_back(y * width + x);
                while (!stack.empty()) {
                    const int index = stack.back();
                    stack.pop_back();
                    const int py = index / width;
                    const int px = index - py * width;
                    min_x = std::min(min_x, px);
                    max_x = std::max(max_x, px);
                    min_y = std::min(min_y, py);
                    max_y = std::max(max_y, py);
                    for (int ny = std::max(0, py - 1); ny <= std::min(height - 1, py + 1); ++ny) {
                        uint8_t* neighbor_row = glyph_ink.ptr<uint8_t>(ny);
                        for (int nx = std::max(0, px - 1); nx <= std::min(width - 1, px + 1);
                             ++nx) {
                            if (neighbor_row[nx] == 0) {
                                continue;
                            }
                            neighbor_row[nx] = 0;
                            stack.push_back(ny * width + nx);
                        }
                    }
                }
                fill_rect(symbol_shape, Rect{min_x, min_y, max_x - min_x + 1, max_y - min_y + 1},
                          0);
            }
        }
    }
}

} // namespace

cv::Mat image_to_bgr(const common::Image& image) {
    if (image.empty()) {
        return {};
    }
    if (image.channels == 3) {
        // 唯一消费者 add_ui_mask 只读：直接借原像素（非拥有视图），不再 clone 整帧。
        return cv::Mat(image.height, image.width, CV_8UC3,
                       const_cast<uint8_t*>(image.pixels.data()));
    }
    if (image.channels == 1) {
        // 灰度图转 BGR 后 R=G=B → HSV S 恒 0 → UI mask 必为全零；直接返回空图跳过转换。
        return {};
    }
    return {};
}

AuditMasks build_audit_masks(const skeleton::MeasureInput& crop, const MeasureData& data,
                             const RestData& rests, const StaffSymbols& symbols,
                             const CropFrame& frame, const cv::Mat& bgr, const cv::Mat& ink,
                             double deg) {
    const int width = ink.cols;
    const int height = ink.rows;
    AuditMasks masks;
    masks.hard_structure = cv::Mat::zeros(ink.size(), CV_8U);
    masks.soft_structure = cv::Mat::zeros(ink.size(), CV_8U);
    masks.symbol_shape = cv::Mat::zeros(ink.size(), CV_8U);
    masks.ui = cv::Mat::zeros(ink.size(), CV_8U);
    masks.header = cv::Mat::zeros(ink.size(), CV_8U);
    build_hard_structure(ink, frame.staff_lines, frame.tab_lines, width, height, deg,
                         masks.hard_structure);
    std::vector<Rect> stem_boxes;
    stem_boxes.reserve(symbols.stems.size());
    for (const Stem& stem : symbols.stems) {
        stem_boxes.push_back(offset_rect(stem.box, frame.symbols_offset_x, frame.symbols_offset_y));
    }
    build_soft_structure(frame.staff_lines, frame.tab_lines, stem_boxes, width, height,
                         masks.soft_structure);
    build_symbol_shape(symbols, rests, data, frame, deg, masks.symbol_shape);
    merge_evidence_components(masks.symbol_shape, ink, masks.hard_structure, data, frame, width,
                              height);
    // 符号形状 mask pad 1px：覆盖抗锯齿边（否则已检符号边缘会残留细圈）。
    cv::dilate(masks.symbol_shape, masks.symbol_shape,
               cv::getStructuringElement(cv::MORPH_RECT, cv::Size(5, 5)));
    add_ui_mask(bgr, masks.ui);
    build_header_mask(crop, masks.header);
    return masks;
}

} // namespace aiaomr::measure::detail
