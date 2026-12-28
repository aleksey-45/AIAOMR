#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

// 视频 UI 竖线伪小节清理（M6）：purify 页 UI mask 可用时以“页面覆盖率 + 边界重叠”为主证据，
// 否则回退彩色暗像素几何判据；窄格 + UI 边界 + 格内无字形墨三条同时满足才并入相邻真小节。
// 只改 boxes，不读/改测量与记号。T2：像素经 RgbView/MaskView 按虚拟 page 坐标访问
// （系统条路径自动按 page_rect origin 平移；窗口外按无 UI/纸底处理）。

namespace aiaomr::skeleton::detail {

namespace {

// 视频 UI 竖线（如 bilibili 播放进度线）在 to_gray 里按“暗彩色→墨”规则映射成黑竖线，会被
// measure_split 当小节线，切出 1.8–2.4 deg 的伪小格（da_shi cell181/150/154：一侧是彩色 UI
// 线、另一侧是真小节线、格内除谱线外无墨）。这里把这种伪格并回相邻真小节——三条同时满足才
// 合并（窄格 + 边界是彩色 UI 竖线 + 格内无字形墨），其余只记 warning，不误丢真小节。
constexpr double kUiBarlineMaxWidthDeg = 3.0;    // 伪格宽上限（dssxk 伪格 1.8–2.4 deg）
constexpr double kUiBarlineColoredRatio = 0.5;   // 边界列在 system 纵向范围内的彩色暗像素占比
constexpr double kUiBarlineMaxGlyphRatio = 0.01; // 格内除谱线外的墨占比上限
constexpr int kUiBarlineChromaMin = 60;          // 饱和彩色（只认 UI 竖线，不认黑线抗锯齿边）
constexpr int kUiBarlineLuminanceMax = 170;      // 同 to_gray 的“暗彩色→墨”阈值
constexpr int kUiBarlineGlyphChromaMax = 40;     // 判“字形墨”的色度上限（视频叠色 chroma 更高）
constexpr int kUiBarlineGlyphLuminanceMax = 110; // 判“字形墨”的亮度上限（叠色残影约 120–180）

double colored_dark_ratio(const RgbView& image, int x, int y0, int y1) {
    if (image.channels() < 3 || image.empty() || y1 <= y0) {
        return 0.0;
    }
    const int top = std::max(y0, image.origin_y);
    const int bottom = std::min(y1, image.origin_y + image.image->height);
    if (bottom <= top || x < image.origin_x || x >= image.origin_x + image.image->width) {
        return 0.0;
    }
    int colored = 0;
    int total = 0;
    for (int y = top; y < bottom; ++y) {
        const uint8_t* pixel = image.pixel(x, y);
        const int max_channel = std::max(pixel[0], std::max(pixel[1], pixel[2]));
        const int min_channel = std::min(pixel[0], std::min(pixel[1], pixel[2]));
        const int luminance = common::luma_rgb(pixel, image.channels());
        if (max_channel - min_channel >= kUiBarlineChromaMin &&
            luminance < kUiBarlineLuminanceMax) {
            ++colored;
        }
        ++total;
    }
    return static_cast<double>(colored) / total;
}

// 窄格内除谱线/弦线行以外的墨占比：真小节至少有音符/数字/休止，伪格只剩横线。
double narrow_box_extra_ink(const RgbView& image, const common::Rect& box,
                            const std::vector<float>& line_rows, double cut, int search_px,
                            int line_pad_px) {
    if (image.channels() < 3 || image.empty() || box.empty() || line_rows.empty() || !(cut > 0.0)) {
        return 1.0;
    }
    const int y0 = std::max(box.y, image.origin_y);
    const int y1 = std::min(box.y1(), image.origin_y + image.image->height);
    const int x0 = std::max(box.x + search_px, image.origin_x);
    const int x1 = std::min(box.x1() - search_px, image.origin_x + image.image->width);
    if (x1 <= x0 || y1 <= y0) {
        return 1.0;
    }
    long long extra = 0;
    long long total = 0;
    for (int y = y0; y < y1; ++y) {
        bool line_row = false;
        for (const float line : line_rows) {
            if (std::abs(static_cast<double>(y) - line) <= line_pad_px) {
                line_row = true;
                break;
            }
        }
        for (int x = x0; x < x1; ++x) {
            if (line_row) {
                continue;
            }
            ++total;
            const uint8_t* pixel = image.pixel(x, y);
            const int max_channel = std::max(pixel[0], std::max(pixel[1], pixel[2]));
            const int min_channel = std::min(pixel[0], std::min(pixel[1], pixel[2]));
            const int luminance = common::luma_rgb(pixel, image.channels());
            // 只把“近中性且足够黑”的像素当字形墨：视频叠色/压缩残影是低对比彩色，
            // 在 to_gray 里也会被映射成暗色，不能算成音符/数字。
            if (max_channel - min_channel <= kUiBarlineGlyphChromaMax &&
                luminance < kUiBarlineGlyphLuminanceMax) {
                ++extra;
            }
        }
    }
    if (total <= 0) {
        return 1.0;
    }
    return static_cast<double>(extra) / static_cast<double>(total);
}

bool ui_barline_boundary(const RgbView& image, int x, int y0, int y1, int search_px) {
    for (int dx = -search_px; dx <= search_px; ++dx) {
        if (colored_dark_ratio(image, x + dx, y0, y1) >= kUiBarlineColoredRatio) {
            return true;
        }
    }
    return false;
}

// 窄伪格合并：左边界是 UI 线 → 并进前一小节；右边界是 UI 线 → 并进后一小节。
// M6：判据不再依赖 video_scale——purify 页 UI mask（bits=255=无证据/UI）可用时，
// 用“页面 UI 覆盖率 + 伪格边界列的 UI 重叠比例”作主证据；mask 不可用/覆盖为 0 时回退
// 彩色暗像素几何证据（原 video_scale 路径的同一判据，不按类名猜）。
constexpr double kUiMaskPageCoverageMin = 0.0002; // 页面 UI mask 覆盖率下限（判定 mask 可用）
constexpr double kUiMaskBoundaryMin = 0.20;       // 边界列附近 UI 像素比例下限
constexpr double kUiMaskBoxCoverageMin = 0.01;    // 伪格内 UI 比例下限（几何证据之一）

double mask_ratio_columns(const MaskView& mask, int center_x, int y0, int y1, int radius) {
    if (mask.empty() || y1 <= y0) {
        return 0.0;
    }
    const int top = std::max(y0, mask.origin_y);
    const int bottom = std::min(y1, mask.storage_bottom());
    long long marked = 0;
    long long total = 0;
    for (int x = center_x - radius; x <= center_x + radius; ++x) {
        if (x < 0 || x >= mask.width()) {
            continue;
        }
        for (int y = top; y < bottom; ++y) {
            ++total;
            if (mask.at(x, y) != 0) {
                ++marked;
            }
        }
    }
    return total > 0 ? static_cast<double>(marked) / static_cast<double>(total) : 0.0;
}

double mask_page_coverage(const MaskView& mask, const common::Rect& content) {
    if (mask.empty() || content.empty()) {
        return 0.0;
    }
    long long marked = 0;
    long long total = 0;
    const int x1 = std::min(content.x1(), mask.width());
    const int y1 = std::min(content.y1(), mask.storage_bottom());
    for (int y = std::max(content.y, mask.origin_y); y < y1; ++y) {
        for (int x = std::max(content.x, 0); x < x1; ++x) {
            ++total;
            if (mask.at(x, y) != 0) {
                ++marked;
            }
        }
    }
    return total > 0 ? static_cast<double>(marked) / static_cast<double>(total) : 0.0;
}

} // namespace

void sanitize_ui_barline_boxes(const RgbView& image, const detail::SystemCore& system, double cut,
                               std::vector<common::Rect>& boxes,
                               std::vector<SkeletonWarning>& warnings, const MaskView& page_mask,
                               const common::Rect& content) {
    if (boxes.size() < 2 || system.deg <= 0.0f || image.empty()) {
        return;
    }
    const bool mask_usable =
        !page_mask.empty() && mask_page_coverage(page_mask, content) >= kUiMaskPageCoverageMin;
    if (image.channels() < 3 && !mask_usable) {
        return;
    }
    std::vector<float> line_rows;
    for (const SystemRow& row : system.rows) {
        line_rows.insert(line_rows.end(), row.lines.begin(), row.lines.end());
    }
    if (line_rows.empty()) {
        return;
    }
    const int search_px = std::max(1, static_cast<int>(std::lround(0.15 * system.deg)));
    const int line_pad_px = std::max(1, static_cast<int>(std::lround(0.10 * system.deg)));
    const auto [min_line, max_line] = std::minmax_element(line_rows.begin(), line_rows.end());
    const int y0 = std::max(image.origin_y, static_cast<int>(std::floor(*min_line)) - line_pad_px);
    const int y1 = std::min(image.origin_y + image.image->height,
                            static_cast<int>(std::ceil(*max_line)) + line_pad_px);
    if (y1 <= y0) {
        return;
    }
    std::vector<common::Rect> kept;
    kept.reserve(boxes.size());
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        common::Rect box = boxes[index];
        if (box.width <= 0 ||
            static_cast<double>(box.width) >= kUiBarlineMaxWidthDeg * system.deg) {
            kept.push_back(box);
            continue;
        }
        bool left_ui =
            image.channels() >= 3 && ui_barline_boundary(image, box.x, y0, y1, search_px);
        bool right_ui =
            image.channels() >= 3 && ui_barline_boundary(image, box.x1() - 1, y0, y1, search_px);
        if (mask_usable) {
            // mask 主证据：伪格边界列附近被 purify 标为“无证据/UI”的比例；并要求伪格内
            // 也有 UI 覆盖，避免把普通窄小节误并。
            const int radius = search_px;
            const double left_mask = mask_ratio_columns(page_mask, box.x, y0, y1, radius);
            const double right_mask = mask_ratio_columns(page_mask, box.x1() - 1, y0, y1, radius);
            const double box_mask = mask_ratio_columns(page_mask, (box.x + box.x1()) / 2, y0, y1,
                                                       std::max(1, box.width / 2));
            const bool mask_boundary =
                (left_mask >= kUiMaskBoundaryMin || right_mask >= kUiMaskBoundaryMin) &&
                box_mask >= kUiMaskBoxCoverageMin;
            left_ui = left_ui || (mask_boundary && left_mask >= right_mask);
            right_ui = right_ui || (mask_boundary && right_mask > left_mask);
        }
        const double glyph_ratio =
            narrow_box_extra_ink(image, box, line_rows, cut, search_px, line_pad_px);
        if ((!left_ui && !right_ui) || glyph_ratio > kUiBarlineMaxGlyphRatio) {
            warnings.push_back(
                {"measure_ui_barline_suspect",
                 "narrow measure box [" + std::to_string(box.x) + "," + std::to_string(box.x1()) +
                     ") width=" + std::to_string(box.width) +
                     " not merged (ui_boundary=" + std::to_string(left_ui || right_ui) +
                     ", extra_ink=" + std::to_string(glyph_ratio) + ")",
                 box});
            kept.push_back(box);
            continue;
        }
        if (left_ui && !kept.empty()) {
            kept.back().width = box.x1() - kept.back().x;
            warnings.push_back({"measure_ui_barline_merged",
                                "video UI vertical line at x=" + std::to_string(box.x) +
                                    " treated as barline; narrow box [" + std::to_string(box.x) +
                                    "," + std::to_string(box.x1()) +
                                    ") merged into previous measure",
                                box});
            continue;
        }
        if (right_ui && index + 1 < boxes.size()) {
            // 并进后一小节：后格左界提前到伪格左界（删掉 UI 线边界）。
            const int next_right = boxes[index + 1].x1();
            boxes[index + 1].x = box.x;
            boxes[index + 1].width = next_right - box.x;
            warnings.push_back({"measure_ui_barline_merged",
                                "video UI vertical line at x=" + std::to_string(box.x1() - 1) +
                                    " treated as barline; narrow box [" + std::to_string(box.x) +
                                    "," + std::to_string(box.x1()) + ") merged into next measure",
                                box});
            continue;
        }
        warnings.push_back({"measure_ui_barline_suspect",
                            "narrow measure box [" + std::to_string(box.x) + "," +
                                std::to_string(box.x1()) + ") could not merge (no neighbor)",
                            box});
        kept.push_back(box);
    }
    boxes = std::move(kept);
}

} // namespace aiaomr::skeleton::detail
