#include "../internal.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "../system/marks.hpp"

namespace aiaomr::skeleton::detail {
namespace {

// S3b 系统 header 判据。来源：旧 v0 score/locate/staff/headers.py（header 字形串右缘）、
// score/locate/skeleton_printed.py::header_items/clef_item/timesig_item/read_key_signature、
// score/locate/skeleton_const.py 的常量，以及本仓库 P 三曲实测（见 build/team/marks/report.md）。
// 长度单位一律 deg（谱线间距 px），x 单位为页面像素；阈值由 SkeletonThresholds.header 提供。

// header 字形搜索窗宽：header_window_deg 与「页剩余宽度 × header_region_ratio」取小，
// 防止窄系统把正文内容并进 header 搜索窗（默认 0.45 在现行页面尺度上不触发）。
int header_window_px(const Gray& gray, int x_left, double deg,
                     const SkeletonThresholds& thresholds) {
    const double by_deg = thresholds.header.window_deg * deg;
    const double by_region =
        thresholds.header.region_ratio * static_cast<double>(std::max(0, gray.width - x_left));
    return std::max(0, static_cast<int>(std::lround(std::min(by_deg, by_region))));
}

// 谱带内每一列（去掉谱线行后）的墨迹列段；header 字形按列段切分。
struct HeaderItem {
    ColumnRun run;
    int abs_x0{0};
    int abs_x1{0};
    bool split{false};   // 谱表中线上方、下方都有墨 → 拍号候选特征
};

int staff_left_edge(const Gray& gray, double cut, const std::vector<float>& staff_lines) {
    if (staff_lines.empty()) {
        return 0;
    }
    const int row = std::clamp(static_cast<int>(std::lround(staff_lines.front())), 0,
                               gray.height - 1);
    for (int x = 0; x < gray.width; ++x) {
        for (int delta = -1; delta <= 1; ++delta) {
            const int y = std::clamp(row + delta, 0, gray.height - 1);
            if (static_cast<double>(gray.at(x, y)) < cut) {
                return x;
            }
        }
    }
    return 0;
}

// 旧 headers.py::find_header_x1 的墨块并串法：从系统左边线开始，块间水平间隙
// <= thresholds.header.join_gap_deg 就并进 header 字形串，返回串右缘 + pad。作为角色法的兜底。
int fallback_header_right(const Gray& gray, double cut, int x_left, double staff_top,
                          double staff_bottom, double deg,
                          const std::vector<float>& staff_lines,
                          const SkeletonThresholds& thresholds, bool loose_start,
                          double band_pad_deg, double window_deg) {
    if (deg <= 0.0) {
        return -1;
    }
    const int y0 = static_cast<int>(std::lround(staff_top - band_pad_deg * deg));
    const int y1 = static_cast<int>(std::lround(staff_bottom + band_pad_deg * deg)) + 1;
    const int x1 =
        std::min(gray.width, x_left + static_cast<int>(std::lround(window_deg * deg)));
    const InkBand band = ink_band(gray, cut, x_left, y0, x1, y1, staff_lines,
                                  thresholds.header.line_row_pad_px, true);
    if (band.empty()) {
        return -1;
    }
    const double min_area =
        thresholds.header.block_min_area_deg2 * deg * deg;
    std::vector<GlyphComponent> blocks;
    for (const GlyphComponent& component : glyph_components(band)) {
        if (static_cast<double>(component.area) < min_area) {
            continue;
        }
        // 被搜索窗右缘截断的块右缘不可信：它是窗口后的内容字形，不算 header 串。
        if (component.x + component.width >= band.width - 1) {
            continue;
        }
        blocks.push_back(component);
    }
    if (blocks.empty()) {
        return -1;
    }
    std::sort(blocks.begin(), blocks.end(),
              [](const GlyphComponent& a, const GlyphComponent& b) { return a.x < b.x; });
    const double start_gap = thresholds.header.start_gap_deg * deg;
    const GlyphComponent* start = nullptr;
    for (const GlyphComponent& block : blocks) {
        if (static_cast<double>(block.x) <= start_gap) {
            start = &block;
            break;
        }
    }
    if (start == nullptr) {
        // V 视频帧的左侧可能被 UI 水印/遮罩挡住，导致 x_left 附近没有墨迹块：
        // 宽松模式直接以第一个墨迹块作为 header 串起点（随后 crop 会按空白列吸附，不会切内容）。
        if (loose_start && !blocks.empty()) {
            start = &blocks.front();
        } else {
            return -1;
        }
    }
    const double join_gap = thresholds.header.join_gap_deg * deg;
    int right = start->x + start->width;
    for (const GlyphComponent& block : blocks) {
        if (block.x <= right) {
            right = std::max(right, block.x + block.width);
            continue;
        }
        if (static_cast<double>(block.x - right) <= join_gap) {
            right = std::max(right, block.x + block.width);
            continue;
        }
        break;
    }
    return x_left + right +
           static_cast<int>(std::lround(thresholds.header.end_pad_deg * deg));
}

std::vector<HeaderItem> header_items(const InkBand& band, int staff_middle_y, double deg) {
    std::vector<HeaderItem> items;
    const int middle = staff_middle_y - band.origin_y;
    for (const ColumnRun& run : column_runs(band, 2)) {
        HeaderItem item;
        item.run = run;
        item.abs_x0 = band.origin_x + run.x0;
        item.abs_x1 = band.origin_x + run.x1;
        bool above = false;
        bool below = false;
        for (int row = 0; row < band.height; ++row) {
            bool any = false;
            for (int column = run.x0; column <= run.x1; ++column) {
                if (band.at(column, row) != 0) {
                    any = true;
                    break;
                }
            }
            if (!any) {
                continue;
            }
            if (row < middle) {
                above = true;
            } else if (row > middle) {
                below = true;
            }
        }
        item.split = above && below;
        (void)deg;
        items.push_back(item);
    }
    std::sort(items.begin(), items.end(),
              [](const HeaderItem& a, const HeaderItem& b) { return a.abs_x0 < b.abs_x0; });
    return items;
}

// 在谱带里截一块子矩形、去空白边后归一化成 16x24 画布；空区域返回 nullopt。
std::optional<GlyphCanvas> digit_canvas(const InkBand& band, int x0, int x1, int y0, int y1) {
    const int left = std::clamp(x0, 0, band.width);
    const int right = std::clamp(x1, 0, band.width);
    const int top = std::clamp(y0, 0, band.height);
    const int bottom = std::clamp(y1, 0, band.height);
    if (right <= left || bottom <= top) {
        return std::nullopt;
    }
    int ink_left = right;
    int ink_right = left;
    int ink_top = bottom;
    int ink_bottom = top;
    for (int row = top; row < bottom; ++row) {
        for (int column = left; column < right; ++column) {
            if (band.at(column, row) == 0) {
                continue;
            }
            ink_left = std::min(ink_left, column);
            ink_right = std::max(ink_right, column);
            ink_top = std::min(ink_top, row);
            ink_bottom = std::max(ink_bottom, row);
        }
    }
    if (ink_right < ink_left || ink_bottom < ink_top) {
        return std::nullopt;
    }
    const int width = ink_right - ink_left + 1;
    const int height = ink_bottom - ink_top + 1;
    std::vector<uint8_t> bits;
    bits.reserve(static_cast<std::size_t>(width) * height);
    for (int row = ink_top; row <= ink_bottom; ++row) {
        for (int column = ink_left; column <= ink_right; ++column) {
            bits.push_back(band.at(column, row));
        }
    }
    return normalize_mask(bits, width, height);
}

}  // namespace

SystemHeader detect_system_header(const Gray& gray, const SystemCore& system, double cut,
                                  const SkeletonThresholds& thresholds, bool video_scale) {
    SystemHeader header;
    if (gray.empty() || system.staff_lines.size() < 2 || system.deg <= 0.0f) {
        header.warnings.push_back(
            {"header_invalid", "system has no decodable staff lines or deg", std::nullopt});
        return header;
    }
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const double staff_bottom = system.staff_lines.back();
    const int staff_middle_y =
        system.staff_lines.size() >= 3
            ? static_cast<int>(std::lround(system.staff_lines[system.staff_lines.size() / 2]))
            : static_cast<int>(std::lround((staff_top + staff_bottom) / 2.0));
    const int x_left = staff_left_edge(gray, cut, system.staff_lines);
    const int y0 = static_cast<int>(
        std::lround(staff_top - thresholds.header.band_pad_deg * deg));
    const int y1 = static_cast<int>(
        std::lround(staff_bottom + thresholds.header.band_pad_deg * deg)) + 1;
    // V 视频的拍号数字比谱表高（4/4 上下叠），band 抬高一点才能把拍号并入 header 串。
    const double fallback_pad = video_scale
                                    ? std::max(thresholds.header.band_pad_deg, 1.2)
                                    : thresholds.header.band_pad_deg;
    // V 视频的 header 从页面左边线起算，常比印刷谱宽（拍号更靠右），窗口单独放大。
    const double fallback_window =
        video_scale ? std::max(thresholds.header.window_deg, 13.0)
                    : thresholds.header.window_deg;
    const int fallback_right =
        fallback_header_right(gray, cut, x_left, staff_top, staff_bottom, deg,
                              system.staff_lines, thresholds, video_scale, fallback_pad,
                              fallback_window);
    const int item_x1 = std::min(
        gray.width,
        (fallback_right >= 0 ? fallback_right
                             : x_left + header_window_px(gray, x_left, deg, thresholds)) +
            3);
    const InkBand band = ink_band(gray, cut, x_left, y0, item_x1, y1, system.staff_lines,
                                  thresholds.header.line_row_pad_px, true);
    if (band.empty()) {
        header.warnings.push_back(
            {"header_invalid", "header band is empty after clipping", std::nullopt});
        return header;
    }
    const std::vector<HeaderItem> items = header_items(band, staff_middle_y, deg);

    // 1) 低音谱号：header 链第一个"宽 + 高"字形；右侧两个小圆点是 F 谱号特征。
    int clef_index = -1;
    for (std::size_t index = 0; index < items.size(); ++index) {
        const double width_deg = static_cast<double>(items[index].run.width()) / deg;
        const double height_deg =
            static_cast<double>(items[index].run.bottom - items[index].run.top + 1) / deg;
        if (width_deg >= thresholds.header.clef_min_width_deg &&
            width_deg <= thresholds.header.clef_max_width_deg &&
            height_deg >= thresholds.header.clef_min_height_deg) {
            clef_index = static_cast<int>(index);
            break;
        }
    }
    if (clef_index < 0) {
        header.warnings.push_back(
            {"clef_not_found", "no clef-sized glyph at system header", std::nullopt});
    } else {
        const int clef_right = items[clef_index].abs_x1;
        const int dot_x0 = clef_right + 1;
        const int dot_x1 = std::min(
            gray.width,
            clef_right + static_cast<int>(std::lround(thresholds.header.clef_dot_reach_deg *
                                                      deg)));
        const InkBand dots_band = ink_band(
            gray, cut, dot_x0, static_cast<int>(std::lround(staff_top)),
            dot_x1, static_cast<int>(std::lround(staff_bottom)) + 1, system.staff_lines,
            thresholds.header.line_row_pad_px, true);
        int dots = 0;
        for (const GlyphComponent& component : glyph_components(dots_band)) {
            const double width_deg = static_cast<double>(component.width) / deg;
            const double height_deg = static_cast<double>(component.height) / deg;
            if (width_deg > thresholds.header.clef_dot_max_deg ||
                height_deg > thresholds.header.clef_dot_max_deg ||
                height_deg < thresholds.header.clef_dot_min_height_deg) {
                continue;
            }
            if (component.area < thresholds.header.clef_dot_min_area) {
                continue;
            }
            ++dots;
        }
        if (dots >= 2) {
            header.clef = Clef::kBass;
            header.clef_explicit = true;
        } else {
            header.warnings.push_back(
                {"clef_dots_missing",
                 "clef-sized glyph found but F-clef dot pair missing; clef left Unknown",
                 common::Rect{clef_right, static_cast<int>(std::lround(staff_top)),
                              static_cast<int>(thresholds.header.clef_dot_reach_deg * deg),
                              static_cast<int>(staff_bottom - staff_top)}});
        }
    }

    // 2) header 字形链：谱号右侧的连续字形（调号升降号、首系统拍号）。链在下面任一条件截止：
    //    - 与前一字形水平间隙 > 1.1deg（真 header 字形之间最多约 1.0deg）；
    //    - 遇到小节线形（反复 |: 的粗线）；
    //    - 字形纵向伸出谱表带 ±0.35deg（那是内容音符/休止，不是 header 字形）。
    //    这样续行系统不会把首格内容误当调号/拍号（Lead 反馈的 time_uncertain 噪声）。
    std::vector<AccidentalKind> kinds;
    int key_right = -1;
    int timesig_index = -1;
    int timesig_right = -1;
    if (clef_index >= 0) {
        int cursor = items[static_cast<std::size_t>(clef_index)].abs_x1;
        for (std::size_t index = static_cast<std::size_t>(clef_index) + 1; index < items.size();
             ++index) {
            const HeaderItem& item = items[index];
            const double width_deg = static_cast<double>(item.run.width()) / deg;
            const double height_deg =
                static_cast<double>(item.run.bottom - item.run.top + 1) / deg;
            const double gap = static_cast<double>(item.abs_x0 - cursor);
            if (gap > thresholds.header.join_gap_deg * deg) {
                break;
            }
            const bool is_timesig =
                item.split && width_deg >= thresholds.header.timesig_run_min_width_deg &&
                width_deg <= thresholds.header.timesig_run_max_width_deg &&
                height_deg >= thresholds.header.timesig_min_height_deg &&
                height_deg <= thresholds.header.timesig_max_height_deg;
            if (is_timesig) {
                timesig_index = static_cast<int>(index);
                break;   // 拍号是 header 字形链的最后一项
            }
            const double page_top = band.origin_y + item.run.top;
            const double page_bottom = band.origin_y + item.run.bottom;
            if (page_top < staff_top - thresholds.header.item_staff_tol_deg * deg ||
                page_bottom > staff_bottom + thresholds.header.item_staff_tol_deg * deg) {
                break;   // 伸出谱表带：内容字形，header 链结束
            }
            if (width_deg >= thresholds.header.barline_like_width_deg &&
                height_deg >= thresholds.header.barline_like_height_deg) {
                break;   // |: 的粗线：header 字形链到此为止
            }
            if (width_deg < thresholds.header.key_run_min_width_deg ||
                width_deg > thresholds.header.key_run_max_width_deg ||
                height_deg <= thresholds.header.key_min_height_deg ||
                height_deg > thresholds.header.key_max_height_deg) {
                cursor = item.abs_x1;   // 谱号圆点等小字形：跳过但不断链
                continue;
            }
            const std::vector<Stroke> strokes = glyph_strokes(band, item.run, deg, thresholds);
            const std::vector<AccidentalKind> item_kinds =
                stroke_kinds(strokes, deg, thresholds);
            if (!item_kinds.empty()) {
                kinds.insert(kinds.end(), item_kinds.begin(), item_kinds.end());
                key_right = item.abs_x1;
            } else if (video_scale && !strokes.empty()) {
                // V 视频尺度下 sharp/flat 分类可能失败；只要字形落在调号几何范围内且有竖笔，
                // 就先认作"调号区域"并记右缘，切 header 时把调号整段裁掉（不猜具体调性）。
                key_right = item.abs_x1;
                header.warnings.push_back(
                    {"key_region_uncertain",
                     "vertical-stroke glyph in key signature area; kind unresolved", std::nullopt});
            }
            cursor = item.abs_x1;
        }
    }

    // 拍号区域：V 视频尺度下与调号粘连/被拆散，直接用"竖向穿过多条线间空隙的宽墨列"识别，
    // 识别结果并入 header 右缘（在切 header 之前完成）。
    if (video_scale && clef_index >= 0) {
        const double window_px = thresholds.header.window_deg * deg;
        const int ts_right = detect_timesig_region_right(
            gray, cut, items[static_cast<std::size_t>(clef_index)].abs_x0, staff_top,
            staff_bottom, system.staff_lines, window_px, deg);
        if (ts_right > 0) {
            timesig_right = std::max(timesig_right, ts_right);
        }
    }

    // 3) 拍号数字：按谱表中线把拍号列段切上下两半，套旧 v0 的 2/4 数字模板。
    if (timesig_index >= 0) {
        const HeaderItem& item = items[static_cast<std::size_t>(timesig_index)];
        const int middle = staff_middle_y - band.origin_y;
        const auto top_canvas =
            digit_canvas(band, item.run.x0, item.run.x1, item.run.top,
                         std::min(item.run.bottom + 1, middle));
        const auto bottom_canvas =
            digit_canvas(band, item.run.x0, item.run.x1, std::max(item.run.top, middle + 1),
                         item.run.bottom + 1);
        const auto top_digit =
            top_canvas ? match_beat_type_canvas(*top_canvas, thresholds)
                       : std::pair<std::optional<int>, double>(std::nullopt, 0.0);
        const auto bottom_digit =
            bottom_canvas ? match_beat_type_canvas(*bottom_canvas, thresholds)
                          : std::pair<std::optional<int>, double>(std::nullopt, 0.0);
        if (top_digit.first.has_value() && bottom_digit.first.has_value()) {
            header.beats = *top_digit.first;
            header.beat_type = *bottom_digit.first;
            header.time_explicit = true;
        } else {
            header.warnings.push_back(
                {"time_uncertain", "time signature glyph found but digits unreadable",
                 common::Rect{item.abs_x0, band.origin_y + item.run.top, item.run.width(),
                              item.run.bottom - item.run.top + 1}});
        }
    }

    // 4) 调号：竖笔配对 → 升降号类别 → fifths。
    const bool has_flat =
        std::any_of(kinds.begin(), kinds.end(),
                    [](AccidentalKind kind) { return kind == AccidentalKind::kFlat; });
    const bool has_sharp =
        std::any_of(kinds.begin(), kinds.end(),
                    [](AccidentalKind kind) { return kind == AccidentalKind::kSharp; });
    const bool has_natural =
        std::any_of(kinds.begin(), kinds.end(),
                    [](AccidentalKind kind) { return kind == AccidentalKind::kNatural; });
    const double accidental_count = static_cast<double>(kinds.size());
    if (has_natural || (has_flat && has_sharp)) {
        header.warnings.push_back(
            {"key_uncertain", "natural or mixed accidental strokes at key signature",
             std::nullopt});
    } else if (accidental_count > thresholds.header.key_max_accidentals) {
        header.warnings.push_back(
            {"key_uncertain", "too many accidentals at key signature", std::nullopt});
    } else if (accidental_count > 0.0) {
        header.key_fifths = static_cast<int>(has_sharp ? accidental_count : -accidental_count);
        header.key_major = true;   // fifths 无法区分大小调；major 只是展示用默认值
        header.key_explicit = true;
    }

    // 5) header_right：取已识别 header 字形（谱号/调号/拍号）的右缘 + 0.4deg pad。
    //    角色法比"墨块并串"更不容易把 |:/第一个内容字形并进来；无角色证据时回退并串法。
    int role_right = -1;
    if (clef_index >= 0) {
        role_right = std::max(role_right, items[static_cast<std::size_t>(clef_index)].abs_x1);
    }
    if (timesig_index >= 0) {
        role_right =
            std::max(role_right, items[static_cast<std::size_t>(timesig_index)].abs_x1);
    }
    role_right = std::max(role_right, key_right);
    role_right = std::max(role_right, timesig_right);
    // 角色法可能漏掉调号（V 视频尺度/调号变化时模板对不上）：用"墨块并串"的兜底右缘
    // 再补一次，避免调号残留在第一格裁片左边；并串遇到大间隙会停，不会吞掉第一个内容字形。
    int header_right = -1;
    if (role_right >= 0) {
        header_right =
            role_right +
            static_cast<int>(std::lround(thresholds.header.end_pad_deg * deg));
    }
    // V 视频尺度下角色可能漏检（调号/拍号模板对不上）：用墨块并串兜底右缘再补一次；
    // 随后 crop 会按"不切内容"的空白列吸附，保证补右缘不会切到第一个音符。P 不启用。
    if (video_scale && fallback_right > header_right) {
        header_right = fallback_right;
    }
    if (header_right >= 0) {
        header.header_right = std::min(gray.width, header_right);
    } else if (fallback_right >= 0) {
        header.header_right = fallback_right;
        header.warnings.push_back(
            {"header_right_fallback",
             "no header glyph role resolved; header_right from glyph-string fallback",
             std::nullopt});
    } else {
        header.warnings.push_back(
            {"header_not_found", "no header glyph block found in search window", std::nullopt});
    }
    return header;
}

}  // namespace aiaomr::skeleton::detail
