// measure 残差墨迹覆盖审计（运行时自检）：检测完符号后找“未被解释的墨迹”。
// 只报告、不猜音符：候选只给形状粗分类 + warning，供 dump/review/assessment 观测。
//
// 输入坐标约定（全部只读小节气信息）：
//   crop.image      完整小节裁片；crop.staff_lines/tab_lines 相对各自子图左上角，
//                   有 staff_local_box/tab_local_box 时加上其偏移换到 crop.image 坐标；
//   StaffSymbols    各符号框相对 staff_image（无 local_box 时 relative 到 crop.image）；
//   MeasureData::evidence / RestData   框相对 TAB 子图（无 local_box 时 crop.image）。
#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure {
namespace {

using common::Rect;

// 标定常量（task-32，新 17 图 da_shi + P/hanabi 回归；单位见名字，deg=谱线间距）。
// 改动这些值要同步 docs/spec/measure_spec.md §5 的标定表并跑 audit 回归测试。
constexpr double kContentBandMarginDeg = 2.6;  // 行区带上下余量：覆盖谱表上下加线/扩展音区
constexpr int kLineMaskThicknessPx = 3;        // 谱线/TAB 弦线整带掩码厚度（±1px）
constexpr int kBorderMarginPx = 2;             // 贴裁片边缘的墨迹不当作候选
constexpr int kMinComponentPx = 24;            // 连通域像素下限（再叠加 options 面积门）
constexpr double kLongHorizontalKernelDeg = 2.4;  // 去长横（谱线残余/beam/小节线）核长
constexpr double kLongVerticalKernelDeg = 2.6;    // 去长竖（符干/小节线）核长
constexpr double kUiMeanGrayMax = 118.0;        // 连通域平均灰度超过此值按半透明 UI 文字过滤
constexpr double kHeaderLeftMaskDeg = 4.0;      // header 首格左缘 clef/调号/TAB 字样掩码宽度
constexpr double kLeftStructMaxXDeg = 1.6;      // 左缘结构字形判定的 x 上限
constexpr double kLeftStructGapDeg = 0.8;       // 候选需比首个已检出内容再靠左这么多才过滤
constexpr double kPrintedTextMaxHeightDeg = 0.82;  // 谱表行外小字（印刷小节号）高上限
constexpr double kPrintedTextMaxWidthDeg = 1.45;   // 谱表行外小字宽上限
// 形状分类（guess）阈值。
constexpr double kGuessWideRestWidthDeg = 1.45;
constexpr double kGuessWideRestHeightDeg = 0.70;
constexpr double kGuessRestHeightMinDeg = 1.1;
constexpr double kGuessRestHeightMaxDeg = 4.5;
constexpr double kGuessRestWidthMaxDeg = 2.6;
constexpr double kGuessRestMaxInkRatio = 0.62;
constexpr double kGuessHeadWidthMinDeg = 0.45;
constexpr double kGuessHeadWidthMaxDeg = 2.4;
constexpr double kGuessHeadHeightMinDeg = 0.5;
constexpr double kGuessHeadHeightMaxDeg = 2.0;
constexpr double kGuessHeadMinInkRatio = 0.48;
constexpr double kGuessStaffExtendedDeg = 2.8;  // 谱表上下扩展音区（加线/加间）参与形状分类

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

void mask_rect(cv::Mat& mask, const Rect& box, int pad) {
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

void mask_points(cv::Mat& mask, const std::vector<common::PointF>& points, int radius) {
    for (const common::PointF& point : points) {
        const int x = static_cast<int>(std::lround(point.x));
        const int y = static_cast<int>(std::lround(point.y));
        if (x < 0 || y < 0 || x >= mask.cols || y >= mask.rows) {
            continue;
        }
        cv::circle(mask, cv::Point(x, y), std::max(1, radius), 255, -1);
    }
}

void mask_polygon(cv::Mat& mask, const std::array<common::PointF, 4>& quad, int pad) {
    std::vector<cv::Point> polygon;
    polygon.reserve(quad.size());
    for (const common::PointF& point : quad) {
        polygon.emplace_back(static_cast<int>(std::lround(point.x)),
                             static_cast<int>(std::lround(point.y)));
    }
    if (polygon.size() < 3) {
        return;
    }
    std::vector<std::vector<cv::Point>> polygons{polygon};
    cv::fillPoly(mask, polygons, 255);
    cv::polylines(mask, polygons, true, 255, std::max(1, pad * 2));
}

Rect offset_rect(const Rect& box, int dx, int dy) {
    return Rect{box.x + dx, box.y + dy, box.width, box.height};
}

// 高饱和彩色 = 视频 UI/播放高亮，不属于印刷墨迹。
cv::Mat saturated_ui_mask(const cv::Mat& bgr) {
    cv::Mat mask = cv::Mat::zeros(bgr.size(), CV_8U);
    if (bgr.empty() || bgr.channels() != 3) {
        return mask;
    }
    cv::Mat hsv;
    cv::cvtColor(bgr, hsv, cv::COLOR_BGR2HSV);
    std::vector<cv::Mat> channels;
    cv::split(hsv, channels);
    cv::Mat saturated;
    cv::threshold(channels[1], saturated, 90, 255, cv::THRESH_BINARY);
    cv::Mat bright;
    cv::threshold(channels[2], bright, 70, 255, cv::THRESH_BINARY);
    cv::bitwise_and(saturated, bright, mask);
    return mask;
}

// crop.image 以 RGB 存放（common::Image），OpenCV 这里用 BGR 前先转。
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

ResidualGuess guess_candidate(const cv::Rect& box, double deg, double ink_ratio,
                              double tab_top, double tab_bottom, double staff_top,
                              double staff_bottom) {
    const double width_deg = box.width / deg;
    const double height_deg = box.height / deg;
    const double center_y = box.y + box.height / 2.0;
    const bool in_tab = tab_top > 0.0 && center_y >= tab_top && center_y <= tab_bottom;
    // 谱表形状分类允许延伸到谱线上下各 kGuessStaffExtendedDeg（加线/扩展音区），
    // 否则谱线上方的漏检符头会被归成 other/漏报。
    const bool in_staff = staff_top > 0.0 &&
                          center_y >= staff_top - kGuessStaffExtendedDeg * deg &&
                          center_y <= staff_bottom + kGuessStaffExtendedDeg * deg;
    if (in_tab) {
        if (height_deg >= 0.4 && height_deg <= 2.4 && width_deg >= 0.1 && width_deg <= 1.8) {
            return ResidualGuess::kTabDigit;
        }
        return ResidualGuess::kOther;
    }
    if (in_staff) {
        // 全休止/粗条：横向、宽、很扁（比符头宽，先判，避免被当成符头）。
        if (width_deg >= kGuessWideRestWidthDeg && height_deg <= kGuessWideRestHeightDeg &&
            ink_ratio >= 0.25) {
            return ResidualGuess::kRest;
        }
        // 休止字形：细长/稀疏（八/四分休止的钩+竖笔）。
        if (height_deg >= kGuessRestHeightMinDeg && height_deg <= kGuessRestHeightMaxDeg &&
            width_deg <= kGuessRestWidthMaxDeg && ink_ratio <= kGuessRestMaxInkRatio) {
            return ResidualGuess::kRest;
        }
        // 符头：实心椭圆，宽高相近、填充率高。
        if (width_deg >= kGuessHeadWidthMinDeg && width_deg <= kGuessHeadWidthMaxDeg &&
            height_deg >= kGuessHeadHeightMinDeg && height_deg <= kGuessHeadHeightMaxDeg &&
            ink_ratio >= kGuessHeadMinInkRatio) {
            return ResidualGuess::kHead;
        }
        return ResidualGuess::kOther;
    }
    return ResidualGuess::kOther;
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

    cv::Mat bgr = image_to_bgr(crop.image);
    const cv::Mat gray = to_gray(crop.image);
    cv::Mat ink = binary_ink_hysteresis(gray);
    cv::Mat mask = cv::Mat::zeros(ink.size(), CV_8U);
    // 1) 谱线/TAB 弦线整带（±1px）掩掉：穿线字形只损失 2-3 行像素，但能把
    //    谱线/弦线的残段彻底去掉（否则会被当残差候选）。
    std::vector<float> all_lines = staff_lines;
    all_lines.insert(all_lines.end(), tab_lines.begin(), tab_lines.end());
    for (const float line : all_lines) {
        const int y = static_cast<int>(std::lround(line));
        if (y < 0 || y >= height) {
            continue;
        }
        cv::line(mask, cv::Point(0, y), cv::Point(width - 1, y), 255,
                 kLineMaskThicknessPx);
    }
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
    double band_top = 0.0;
    double band_bottom = static_cast<double>(height);
    const bool has_staff = !staff_lines.empty();
    const bool has_tab = !tab_lines.empty();
    if (has_staff && has_tab) {
        band_top = std::min(staff_top, tab_top) - kContentBandMarginDeg * deg;
        band_bottom = std::max(staff_bottom, tab_bottom) + kContentBandMarginDeg * deg;
    } else if (has_staff) {
        band_top = staff_top - kContentBandMarginDeg * deg;
        band_bottom = staff_bottom + kContentBandMarginDeg * deg;
    } else if (has_tab) {
        band_top = tab_top - kContentBandMarginDeg * deg;
        band_bottom = tab_bottom + kContentBandMarginDeg * deg;
    }
    band_top = std::max(0.0, band_top);
    band_bottom = std::min(static_cast<double>(height), band_bottom);
    // 行区带外：标题/印刷号/UI 区域不作为审计对象（文档里注明只审 staff/TAB 带内）。
    if (band_top > 0.0) {
        cv::rectangle(mask, cv::Point(0, 0), cv::Point(width - 1, static_cast<int>(band_top)),
                      255, -1);
    }
    if (band_bottom < height) {
        cv::rectangle(mask, cv::Point(0, static_cast<int>(band_bottom)),
                      cv::Point(width - 1, height - 1), 255, -1);
    }
    // 2) 饱和彩色 UI / 视频高亮。
    cv::Mat ui = saturated_ui_mask(bgr);
    if (!ui.empty()) {
        cv::Mat ui_dilated;
        cv::dilate(ui, ui_dilated, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3)));
        mask.setTo(255, ui_dilated);
    }
    // 2c) header 保留在裁片里的系统首格：左缘 clef/调号/TAB 字样是结构字形，不是漏检。
    if (crop.header_clipped) {
        const int header_width = std::min(
            width, std::max(1, static_cast<int>(std::lround(kHeaderLeftMaskDeg * deg))));
        cv::rectangle(mask, cv::Point(0, 0), cv::Point(header_width - 1, height - 1), 255, -1);
    }
    // 3) 已检出符号 + 已知排除区。
    for (const NoteHead& head : symbols.noteheads) {
        mask_rect(mask, offset_rect(head.box, staff_offset_x, staff_offset_y), 2);
    }
    for (const Stem& stem : symbols.stems) {
        mask_rect(mask, offset_rect(stem.box, staff_offset_x, staff_offset_y), 1);
    }
    for (const BeamMark& beam : symbols.beams) {
        std::array<common::PointF, 4> quad{};
        for (std::size_t i = 0; i < quad.size(); ++i) {
            quad[i] = common::PointF{beam.quad[i].x + static_cast<float>(staff_offset_x),
                                     beam.quad[i].y + static_cast<float>(staff_offset_y)};
        }
        mask_polygon(mask, quad, 2);
    }
    for (const FlagMark& flag : symbols.flags) {
        mask_rect(mask, offset_rect(flag.box, staff_offset_x, staff_offset_y), 2);
        std::vector<common::PointF> ink_points;
        ink_points.reserve(flag.ink.size());
        for (const common::PointF& point : flag.ink) {
            ink_points.push_back(common::PointF{point.x + static_cast<float>(staff_offset_x),
                                                point.y + static_cast<float>(staff_offset_y)});
        }
        mask_points(mask, ink_points, 2);
    }
    for (const Accidental& accidental : symbols.accidentals) {
        mask_rect(mask, offset_rect(accidental.box, staff_offset_x, staff_offset_y), 1);
    }
    for (const DotMark& dot : symbols.dots) {
        mask_rect(mask, offset_rect(dot.box, staff_offset_x, staff_offset_y), 1);
    }
    for (const ConnectorMark& connector : symbols.connectors) {
        mask_rect(mask, offset_rect(connector.box, staff_offset_x, staff_offset_y), 1);
        std::vector<common::PointF> points;
        points.reserve(connector.points.size());
        for (const common::PointF& point : connector.points) {
            points.push_back(common::PointF{point.x + static_cast<float>(staff_offset_x),
                                            point.y + static_cast<float>(staff_offset_y)});
        }
        mask_points(mask, points, 2);
    }
    for (const StaffRest& rest : rests.rests) {
        mask_rect(mask, offset_rect(rest.box, staff_offset_x, staff_offset_y), 1);
        for (const Rect& hook : rest.hook_boxes) {
            mask_rect(mask, offset_rect(hook, staff_offset_x, staff_offset_y), 1);
        }
        for (const Rect& dot : rest.dot_boxes) {
            mask_rect(mask, offset_rect(dot, staff_offset_x, staff_offset_y), 1);
        }
    }
    for (const Evidence& evidence : rests.evidence) {
        mask_rect(mask, offset_rect(evidence.box, staff_offset_x, staff_offset_y), 1);
    }
    for (const Evidence& evidence : symbols.evidence) {
        mask_rect(mask, offset_rect(evidence.box, staff_offset_x, staff_offset_y), 1);
    }
    // TAB 证据/原因码框：相对 TAB 子图。
    for (const Evidence& evidence : data.evidence) {
        mask_rect(mask, offset_rect(evidence.box, tab_offset_x, tab_offset_y), 1);
    }
    for (const Rect& exclusion : crop.glyph_exclusions) {
        mask_rect(mask, exclusion, 1);
    }

    // 4) 残差 = 墨 - 掩码；去掉长横/长竖（谱线残余、符干、小节线）。
    cv::Mat residual;
    cv::Mat mask_inverse;
    cv::bitwise_not(mask, mask_inverse);
    cv::bitwise_and(ink, mask_inverse, residual);
    // 去掉长横/长竖（谱线残余、beam、符干、小节线）。kernel 必须明显长于单个字形
    // （符头宽 ~1.2-1.5deg、休止高 ~2-4deg），否则会把漏检符头/休止也当成“长线”删掉。
    const int h_kernel =
        std::max(5, static_cast<int>(std::lround(kLongHorizontalKernelDeg * deg)));
    const int v_kernel =
        std::max(5, static_cast<int>(std::lround(kLongVerticalKernelDeg * deg)));
    cv::Mat horizontal;
    cv::morphologyEx(residual, horizontal, cv::MORPH_OPEN,
                     cv::getStructuringElement(cv::MORPH_RECT, cv::Size(h_kernel, 1)));
    cv::Mat vertical;
    cv::morphologyEx(residual, vertical, cv::MORPH_OPEN,
                     cv::getStructuringElement(cv::MORPH_RECT, cv::Size(1, v_kernel)));
    cv::subtract(residual, horizontal, residual);
    cv::subtract(residual, vertical, residual);
    // 轻微闭运算把同一字形的断笔连回来，再找连通域。
    cv::morphologyEx(residual, residual, cv::MORPH_CLOSE,
                     cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3)));

    const int min_area_px = std::max(
        kMinComponentPx,
        static_cast<int>(std::lround(options.min_candidate_area_deg2 * deg * deg)));
    // 左侧结构字形（clef / TAB 的 B/T/A 字样）不在已检出符号里：候选若整体落在
    // “第一个已检出内容”左侧 0.8deg 以外，视为结构字形过滤。
    int content_start_x = width;
    const auto consider_content_x = [&content_start_x](const Rect& box, int offset_x) {
        if (box.empty() || box.width <= 0 || box.x <= kBorderMarginPx) {
            return;  // 忽略 x=0/贴边的异常框（否则会把整个左缘当成“结构区”）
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
    for (const Evidence& evidence : rests.evidence) {
        consider_content_x(evidence.box, staff_offset_x);
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int component_count =
        cv::connectedComponentsWithStats(residual, labels, stats, centroids, 8);
    std::vector<ResidualCandidate> candidates;
    for (int label = 1; label < component_count; ++label) {
        const int left = stats.at<int>(label, cv::CC_STAT_LEFT);
        const int top = stats.at<int>(label, cv::CC_STAT_TOP);
        const int component_width = stats.at<int>(label, cv::CC_STAT_WIDTH);
        const int component_height = stats.at<int>(label, cv::CC_STAT_HEIGHT);
        const int area = stats.at<int>(label, cv::CC_STAT_AREA);
        if (area < min_area_px || component_width < 2 || component_height < 3) {
            continue;
        }
        // 视频 UI 文字/水印是半透明灰（墨值偏亮），印刷谱字是接近黑的实墨：按连通域
        // 平均灰度过滤，避免半透明字幕条被当成漏检字形。
        int64_t gray_sum = 0;
        int gray_count = 0;
        for (int dy = 0; dy < component_height; ++dy) {
            const int* label_row = labels.ptr<int>(top + dy);
            const uint8_t* gray_row = gray.ptr<uint8_t>(top + dy);
            for (int dx = 0; dx < component_width; ++dx) {
                if (label_row[left + dx] == label) {
                    gray_sum += gray_row[left + dx];
                    ++gray_count;
                }
            }
        }
        const double mean_gray = gray_count > 0
                                     ? static_cast<double>(gray_sum) / gray_count
                                     : 0.0;
        if (left <= kBorderMarginPx || top <= kBorderMarginPx ||
            left + component_width >= width - kBorderMarginPx ||
            top + component_height >= height - kBorderMarginPx) {
            continue;
        }
        if (component_width >= 8 * deg || component_height >= 9 * deg) {
            continue;
        }
        const double center_y = top + component_height / 2.0;
        if (center_y < band_top || center_y > band_bottom) {
            continue;
        }
        const int box_area = component_width * component_height;
        const double ink_ratio = box_area > 0 ? static_cast<double>(area) / box_area : 0.0;
        ResidualCandidate candidate;
        candidate.box = Rect{left, top, component_width, component_height};
        candidate.area = area;
        candidate.ink_ratio = ink_ratio;
        candidate.guess = guess_candidate(cv::Rect(left, top, component_width, component_height),
                                          deg, ink_ratio, tab_top, tab_bottom, staff_top,
                                          staff_bottom);
        if (candidate.guess == ResidualGuess::kOther && mean_gray > kUiMeanGrayMax) {
            continue;  // 半透明 UI 文字/水印
        }
        // 谱表行外的小号文字字形（印刷小节号等）：比符头矮、可读字高在 0.8deg 以内，
        // 且位于谱线上方/下方行区。印刷小节号不是漏检，掩码没有单独几何框，按此口径过滤。
        const double center_y_deg = (top + component_height / 2.0) / deg;
        const double staff_top_deg = staff_top / deg;
        const double staff_bottom_deg = staff_bottom / deg;
        const bool outside_staff =
            staff_top > 0.0 && (center_y_deg < staff_top_deg - 0.2 ||
                                center_y_deg > staff_bottom_deg + 0.2);
        if (outside_staff && component_height / deg <= kPrintedTextMaxHeightDeg &&
            component_width / deg <= kPrintedTextMaxWidthDeg) {
            continue;  // 印刷小节号/标题小字
        }
        if (content_start_x < width &&
            left + component_width <
                content_start_x - static_cast<int>(std::lround(kLeftStructGapDeg * deg)) &&
            left < static_cast<int>(std::lround(kLeftStructMaxXDeg * deg))) {
            continue;  // 左侧结构字形（clef/TAB 字样）
        }
        candidates.push_back(candidate);
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const ResidualCandidate& left, const ResidualCandidate& right) {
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

    // 5) uncovered_ink_ratio = 残差墨迹 / 有效字形墨迹（行区带内、去掉行线后）。
    cv::Mat valid_region = cv::Mat::zeros(ink.size(), CV_8U);
    cv::rectangle(valid_region, cv::Point(0, static_cast<int>(band_top)),
                  cv::Point(width - 1, static_cast<int>(band_bottom)), 255, -1);
    cv::Mat valid_ink;
    cv::bitwise_and(ink, valid_region, valid_ink);
    cv::bitwise_and(residual, valid_region, residual);
    const int valid_pixels = cv::countNonZero(valid_ink);
    const int residual_pixels = cv::countNonZero(residual);
    audit.uncovered_ink_ratio =
        valid_pixels > 0 ? static_cast<double>(residual_pixels) / valid_pixels : 0.0;

    // 6) warning（不静默）：uncovered_ink 只在有候选时给（warning 必须能对应到候选）；
    //    有残差但候选全被门限过滤时给 uncovered_ink_no_candidate，明确这是掩码/门限盲区。
    if (audit.uncovered_ink_ratio >= options.min_uncovered_ratio) {
        std::string message = "uncovered ink ratio " +
                              std::to_string(audit.uncovered_ink_ratio) + " (" +
                              std::to_string(residual_pixels) + "/" +
                              std::to_string(valid_pixels) + " px)";
        if (!candidates.empty()) {
            audit.warnings.push_back(
                {"uncovered_ink", message, std::optional<Rect>(candidates.front().box)});
        } else {
            audit.warnings.push_back(
                {"uncovered_ink_no_candidate",
                 message + "; all residual components were filtered by size/shape/position gates",
                 std::nullopt});
        }
    }
    int head_count = 0;
    int rest_count = 0;
    int tab_digit_count = 0;
    for (const ResidualCandidate& candidate : candidates) {
        switch (candidate.guess) {
            case ResidualGuess::kHead: ++head_count; break;
            case ResidualGuess::kRest: ++rest_count; break;
            case ResidualGuess::kTabDigit: ++tab_digit_count; break;
            case ResidualGuess::kOther: break;
        }
    }
    if (rest_count > 0) {
        audit.warnings.push_back(
            {"residual_rest", "unexplained rest-like ink components: " +
                                  std::to_string(rest_count),
             std::nullopt});
    }
    if (head_count > 0) {
        audit.warnings.push_back(
            {"residual_head", "unexplained head-like ink components: " +
                                  std::to_string(head_count),
             std::nullopt});
    }
    if (tab_digit_count > 0) {
        audit.warnings.push_back(
            {"residual_tab_digit", "unexplained TAB digit-like ink components: " +
                                       std::to_string(tab_digit_count),
             std::nullopt});
    }
    audit.candidates = std::move(candidates);
    return audit;
}

}  // namespace aiaomr::measure
