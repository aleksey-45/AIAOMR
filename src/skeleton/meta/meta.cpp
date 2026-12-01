#include "../internal.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "meta_internal.hpp"
#include "../system/marks.hpp"

namespace aiaomr::skeleton::detail {
namespace {

// 单个 staff 行的 header 检测结果：谱号+调号（该行自身）与拍号（独立识别）。
struct BandHeader {
    Clef clef{Clef::kUnknown};
    bool clef_explicit{false};
    int key_fifths{0};
    bool key_major{true};
    bool key_explicit{false};
    int clef_key_right{0};
    int beats{0};
    int beat_type{0};
    bool time_explicit{false};
    int time_right{0};
    int header_right{0};
    common::Rect clef_box;
    common::Rect key_box;
    common::Rect time_box;
    std::vector<SkeletonWarning> warnings;
};


// 检测一条 staff 行：谱号 → 调号（只在该行谱带内）→ 拍号（单独搜索）。
BandHeader detect_band_header(const Gray& gray, double cut, const std::vector<float>& lines,
                              double deg, const SkeletonThresholds& thresholds,
                              bool video_scale, bool extend_with_fallback, int x_left) {
    BandHeader result;
    const double staff_top = lines.front();
    const double staff_bottom = lines.back();
    const int staff_middle_y =
        lines.size() >= 3
            ? static_cast<int>(std::lround(lines[lines.size() / 2]))
            : static_cast<int>(std::lround((staff_top + staff_bottom) / 2.0));
    const int y0 =
        static_cast<int>(std::lround(staff_top - thresholds.header.band_pad_deg * deg));
    const int y1 =
        static_cast<int>(std::lround(staff_bottom + thresholds.header.band_pad_deg * deg)) + 1;
    const double fallback_pad =
        video_scale ? std::max(thresholds.header.band_pad_deg, 1.2)
                    : thresholds.header.band_pad_deg;
    const double fallback_window =
        video_scale ? std::max(thresholds.header.window_deg, 13.0)
                    : thresholds.header.window_deg;
    const int fallback_right =
        fallback_header_right(gray, cut, x_left, staff_top, staff_bottom, deg, lines,
                              thresholds, video_scale, fallback_pad, fallback_window);
    const int item_x1 = std::min(
        gray.width,
        (fallback_right >= 0 ? fallback_right
                             : x_left + header_window_px(gray, x_left, deg, thresholds)) +
            3);
    const InkBand band = ink_band(gray, cut, x_left, y0, item_x1, y1, lines,
                                  thresholds.common.line_row_pad_px, true);
    if (band.empty()) {
        result.warnings.push_back(
            {"header_invalid", "header band is empty after clipping", std::nullopt});
        return result;
    }
    const std::vector<HeaderItem> items = header_items(band, staff_middle_y, deg);

    // 1) 谱号：该行第一个“宽 + 高”字形；右侧两个小圆点是 F 谱号特征。
    // 视频帧/低分辨率会把“谱号 + 冒号 + 调号”粘成一个宽列段，正常宽度闸会跳过它，
    // 接着误把调号簇当谱号。这里对超宽列段再找一次“谱号实体块”（面积大的实心块），
    // 找到就取它当谱号并把调号留在后续链里。
    // V 视频帧的谱号高度会被压缩到 3.29deg 左右（阈值 3.3 卡边）；按视频尺度放宽 12%。
    const double clef_min_height =
        video_scale ? thresholds.header.clef_min_height_deg * 0.88
                    : thresholds.header.clef_min_height_deg;
    int clef_index = -1;
    common::Rect clef_component_box;
    for (std::size_t index = 0; index < items.size(); ++index) {
        const double width_deg = static_cast<double>(items[index].run.width()) / deg;
        const double height_deg =
            static_cast<double>(items[index].run.bottom - items[index].run.top + 1) / deg;
        if (width_deg >= thresholds.header.clef_min_width_deg &&
            width_deg <= thresholds.header.clef_max_width_deg &&
            height_deg >= clef_min_height) {
            clef_index = static_cast<int>(index);
            break;
        }
        if (width_deg <= thresholds.header.clef_max_width_deg || height_deg < clef_min_height ||
            width_deg > 5.5) {
            continue;
        }
        const std::vector<GlyphComponent> components = glyph_components(band);
        int best_area = 0;
        for (const GlyphComponent& component : components) {
            if (component.x < items[index].run.x0 ||
                component.x + component.width - 1 > items[index].run.x1) {
                continue;
            }
            const double component_width = static_cast<double>(component.width) / deg;
            const double component_height = static_cast<double>(component.height) / deg;
            if (component_width < thresholds.header.clef_min_width_deg ||
                component_width > thresholds.header.clef_max_width_deg ||
                component_height < clef_min_height) {
                continue;
            }
            if (component.area > best_area) {
                best_area = component.area;
                clef_component_box = common::Rect{band.origin_x + component.x,
                                                  band.origin_y + component.y,
                                                  component.width, component.height};
            }
        }
        if (!clef_component_box.empty()) {
            clef_index = static_cast<int>(index);
            break;
        }
    }
    if (clef_index < 0) {
        result.warnings.push_back(
            {"clef_not_found", "no clef-sized glyph at system header", std::nullopt});
    } else {
        const int clef_right = clef_component_box.empty()
                                   ? items[static_cast<std::size_t>(clef_index)].abs_x1
                                   : clef_component_box.x1();
        const int dot_x0 = clef_right + 1;
        const int dot_x1 = std::min(
            gray.width,
            clef_right + static_cast<int>(
                             std::lround(thresholds.header.clef_dot_reach_deg * deg)));
        const InkBand dots_band =
            ink_band(gray, cut, dot_x0, static_cast<int>(std::lround(staff_top)), dot_x1,
                     static_cast<int>(std::lround(staff_bottom)) + 1, lines,
                     thresholds.common.line_row_pad_px, true);
        int dots = 0;
        // 点对属于谱号字形：clef_box 要包住冒号，否则 header 切线会落在谱号和点之间，
        // 裁片把谱号切掉、冒号留在第一格（实测 gallery/yuai 每系统首格）。
        int dots_right = clef_right;
        for (const GlyphComponent& component : glyph_components(dots_band)) {
            const double width_deg = static_cast<double>(component.width) / deg;
            const double height_deg = static_cast<double>(component.height) / deg;
            bool dot = width_deg <= thresholds.header.clef_dot_max_deg &&
                       height_deg >= thresholds.header.clef_dot_min_height_deg;
            int dot_weight = 1;
            if (dot && height_deg > thresholds.header.clef_dot_max_deg) {
                // V 视频帧两个点会糊成一个高块（宽不变、高约 1.5deg）：按一对点计。
                if (!video_scale ||
                    height_deg > thresholds.header.clef_dot_max_deg * 1.8) {
                    dot = false;
                } else {
                    dot_weight = 2;
                }
            }
            if (!dot ||
                component.area <
                    static_cast<int>(std::lround(
                        thresholds.header.clef_dot_min_area_deg2 * deg * deg))) {
                continue;
            }
            dots += dot_weight;
            dots_right = std::max(
                dots_right, dots_band.origin_x + component.x + component.width - 1);
        }
        const HeaderItem& clef_item = items[static_cast<std::size_t>(clef_index)];
        const common::Rect clef_base =
            clef_component_box.empty()
                ? common::Rect{clef_item.abs_x0, band.origin_y + clef_item.run.top,
                               clef_item.run.width(),
                               clef_item.run.bottom - clef_item.run.top + 1}
                : clef_component_box;
        result.clef_box = common::Rect{clef_base.x, clef_base.y,
                                       std::max(clef_base.x1(), dots_right) - clef_base.x,
                                       clef_base.height};
        if (dots >= 2) {
            result.clef = Clef::kBass;
            result.clef_explicit = true;
        } else {
            result.warnings.push_back(
                {"clef_dots_missing",
                 "clef-sized glyph found but F-clef dot pair missing; clef left Unknown",
                 common::Rect{clef_right, static_cast<int>(std::lround(staff_top)),
                              static_cast<int>(thresholds.header.clef_dot_reach_deg * deg),
                              static_cast<int>(staff_bottom - staff_top)}});
        }
    }

    // 2) 调号：谱号右侧的连续字形；遇到拍号/小节线形/内容字形/大间隙就停。
    // 2) header 字形链：谱号右侧连续字形；遇到大间隙/小节线形/内容字形就停。
    //    调号、拍号都在这个链内，但各自独立识别（拍号不依赖调号是否成功）。
    std::vector<AccidentalKind> kinds;
    int key_right = -1;
    int timesig_index = -1;
    int chain_end = static_cast<int>(items.size());
    if (clef_index >= 0) {
        int cursor = items[static_cast<std::size_t>(clef_index)].abs_x1;
        for (std::size_t index = static_cast<std::size_t>(clef_index) + 1;
             index < items.size(); ++index) {
            const HeaderItem& item = items[index];
            const double width_deg = static_cast<double>(item.run.width()) / deg;
            const double height_deg =
                static_cast<double>(item.run.bottom - item.run.top + 1) / deg;
            const double gap = static_cast<double>(item.abs_x0 - cursor);
            if (gap > thresholds.header.join_gap_deg * deg) {
                chain_end = static_cast<int>(index);
                break;
            }
            const double page_top = band.origin_y + item.run.top;
            const double page_bottom = band.origin_y + item.run.bottom;
            if (page_top < staff_top - thresholds.header.item_staff_tol_deg * deg ||
                page_bottom > staff_bottom + thresholds.header.item_staff_tol_deg * deg) {
                chain_end = static_cast<int>(index);
                break;   // 伸出谱表带：内容字形
            }
            if (width_deg >= thresholds.header.barline_like_width_deg &&
                height_deg >= thresholds.header.barline_like_height_deg) {
                chain_end = static_cast<int>(index);
                break;   // |: 的粗线
            }
            cursor = item.abs_x1;
        }
        cursor = items[static_cast<std::size_t>(clef_index)].abs_x1;
        for (std::size_t index = static_cast<std::size_t>(clef_index) + 1;
             index < static_cast<std::size_t>(chain_end); ++index) {
            const HeaderItem& item = items[index];
            const double width_deg = static_cast<double>(item.run.width()) / deg;
            const double height_deg =
                static_cast<double>(item.run.bottom - item.run.top + 1) / deg;
            if (is_timesig_geometry(item, deg, thresholds)) {
                timesig_index = static_cast<int>(index);
                break;   // 拍号是 header 链的最后一项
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
                const common::Rect item_box{item.abs_x0, band.origin_y + item.run.top,
                                            item.run.width(),
                                            item.run.bottom - item.run.top + 1};
                if (result.key_box.empty()) {
                    result.key_box = item_box;
                } else {
                    const int union_x0 = std::min(result.key_box.x, item_box.x);
                    const int union_y0 = std::min(result.key_box.y, item_box.y);
                    const int union_x1 = std::max(result.key_box.x1(), item_box.x1());
                    const int union_y1 = std::max(result.key_box.y1(), item_box.y1());
                    result.key_box = common::Rect{union_x0, union_y0, union_x1 - union_x0,
                                                  union_y1 - union_y0};
                }
            } else if (video_scale && !strokes.empty()) {
                key_right = item.abs_x1;
                const common::Rect item_box{item.abs_x0, band.origin_y + item.run.top,
                                            item.run.width(),
                                            item.run.bottom - item.run.top + 1};
                if (result.key_box.empty()) {
                    result.key_box = item_box;
                } else {
                    const int union_x0 = std::min(result.key_box.x, item_box.x);
                    const int union_y0 = std::min(result.key_box.y, item_box.y);
                    const int union_x1 = std::max(result.key_box.x1(), item_box.x1());
                    const int union_y1 = std::max(result.key_box.y1(), item_box.y1());
                    result.key_box = common::Rect{union_x0, union_y0, union_x1 - union_x0,
                                                  union_y1 - union_y0};
                }
                result.warnings.push_back(
                    {"key_region_uncertain",
                     "vertical-stroke glyph in key signature area; kind unresolved", std::nullopt});
            }
            cursor = item.abs_x1;
        }
    }

    // 3) 拍号：链内第一个“上下 split 的宽字形”；数字模板识别拍数/拍值。
    int timesig_right = -1;
    if (timesig_index >= 0) {
        const HeaderItem& item = items[static_cast<std::size_t>(timesig_index)];
        const TimesigGlyph glyph = read_timesig_glyph(band, item, staff_middle_y, deg, thresholds);
        result.time_box = common::Rect{item.abs_x0, band.origin_y + item.run.top,
                                       item.run.width(),
                                       item.run.bottom - item.run.top + 1};
        if (glyph.digits_ok) {
            result.beats = glyph.beats;
            result.beat_type = glyph.beat_type;
            result.time_explicit = true;
        } else {
            result.warnings.push_back(
                {"time_uncertain", "time signature glyph found but digits unreadable",
                 common::Rect{item.abs_x0, band.origin_y + item.run.top, item.run.width(),
                              item.run.bottom - item.run.top + 1}});
        }
        timesig_right = item.abs_x1;
    }
    if (video_scale && clef_index >= 0) {
        const double window_px = thresholds.header.window_deg * deg;
        const int ts_right = detect_timesig_region_right(
            gray, cut, items[static_cast<std::size_t>(clef_index)].abs_x0, staff_top,
            staff_bottom, lines, window_px, deg);
        if (ts_right > 0) {
            timesig_right = std::max(timesig_right, ts_right);
        }
    }
    result.time_right = std::max(0, timesig_right);

    const bool has_flat =
        std::any_of(kinds.begin(), kinds.end(),
                    [](AccidentalKind kind) { return kind == AccidentalKind::kFlat; });
    const bool has_sharp =
        std::any_of(kinds.begin(), kinds.end(),
                    [](AccidentalKind kind) { return kind == AccidentalKind::kSharp; });
    const double accidental_count = static_cast<double>(kinds.size());
    if (has_flat && has_sharp) {
        result.warnings.push_back(
            {"key_uncertain", "mixed flat/sharp strokes at key signature", std::nullopt});
    } else if (accidental_count > thresholds.header.key_max_accidentals) {
        result.warnings.push_back(
            {"key_uncertain", "too many accidentals at key signature", std::nullopt});
    } else if (accidental_count > 0.0) {
        result.key_fifths = static_cast<int>(has_sharp ? accidental_count : -accidental_count);
        result.key_major = true;
        result.key_explicit = true;
    }

    // 5) 该行 header 建议切线：谱号+调号、拍号各自右缘取 max，再加 end_pad。
    int clef_key_right = -1;
    if (clef_index >= 0) {
        // 用 clef_box 右缘（含 F 谱号冒号点对），否则 header 切线会落在谱号与点之间。
        clef_key_right = result.clef_box.empty() ? items[static_cast<std::size_t>(clef_index)].abs_x1
                                                 : result.clef_box.x1();
    }
    clef_key_right = std::max(clef_key_right, key_right);
    result.clef_key_right = std::max(0, clef_key_right);
    int proposal = -1;
    const int role_right = std::max(clef_key_right, timesig_right);
    if (role_right >= 0) {
        proposal = role_right + static_cast<int>(std::lround(thresholds.header.end_pad_deg * deg));
    }
    if (extend_with_fallback && fallback_right > proposal) {
        proposal = fallback_right;
    }
    if (proposal >= 0) {
        result.header_right = std::min(gray.width, proposal);
    } else if (fallback_right >= 0) {
        result.header_right = fallback_right;
        result.warnings.push_back(
            {"header_right_fallback",
             "no header glyph role resolved; header_right from glyph-string fallback",
             std::nullopt});
    } else {
        result.warnings.push_back(
            {"header_not_found", "no header glyph block found in search window", std::nullopt});
    }
    return result;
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
    const int x_left =
        staff_left_edge(gray, cut, system.staff_lines,
                    std::max(1, static_cast<int>(std::lround(
                                    thresholds.header.left_run_min_deg * system.deg))));
    int staff_row_count = 0;
    for (const SystemRow& row : system.rows) {
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            ++staff_row_count;
        }
    }
    const bool extend_with_fallback = video_scale || staff_row_count > 1;

    struct StaffRowRef {
        int row_index{0};
        const std::vector<float>* lines{nullptr};
    };
    std::vector<StaffRowRef> staff_rows;
    for (std::size_t index = 0; index < system.rows.size(); ++index) {
        const SystemRow& row = system.rows[index];
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            staff_rows.push_back(
                StaffRowRef{static_cast<int>(index), &row.lines});
        }
    }
    if (staff_rows.empty()) {
        // 兼容路径：没有 rows 信息时，把整条谱表当作单行。
        staff_rows.push_back(StaffRowRef{0, &system.staff_lines});
    }

    auto add_warning_once = [&header](const SkeletonWarning& warning) {
        for (const SkeletonWarning& existing : header.warnings) {
            if (existing.code == warning.code && existing.message == warning.message) {
                return;
            }
        }
        header.warnings.push_back(warning);
    };

    for (std::size_t index = 0; index < staff_rows.size(); ++index) {
        const BandHeader band_header =
            detect_band_header(gray, cut, *staff_rows[index].lines, deg, thresholds, video_scale,
                               extend_with_fallback, x_left);
        RowHeader row_header;
        row_header.kind = RowKind::kStaff;
        row_header.row_index = staff_rows[index].row_index;
        row_header.clef = band_header.clef;
        row_header.clef_explicit = band_header.clef_explicit;
        row_header.key_fifths = band_header.key_fifths;
        row_header.key_major = band_header.key_major;
        row_header.key_explicit = band_header.key_explicit;
        row_header.clef_key_right = band_header.clef_key_right;
        row_header.beats = band_header.beats;
        row_header.beat_type = band_header.beat_type;
        row_header.time_explicit = band_header.time_explicit;
        row_header.time_right = band_header.time_right;
        row_header.header_right = band_header.header_right;
        row_header.clef_box = band_header.clef_box;
        row_header.key_box = band_header.key_box;
        row_header.time_box = band_header.time_box;
        for (const SkeletonWarning& warning : band_header.warnings) {
            add_warning_once(warning);
        }
        header.rows.push_back(row_header);
    }
    return header;
}

}  // namespace aiaomr::skeleton::detail
