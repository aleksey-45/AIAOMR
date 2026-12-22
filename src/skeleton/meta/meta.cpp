#include "../internal/header.hpp"
#include "../internal/image.hpp"
#include "../internal/system_detect.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include "meta_internal.hpp"
#include "../system/common.hpp"

namespace aiaomr::skeleton::detail {
namespace {

// 检测一条 staff 行：谱号 → 调号（只在该行谱带内）→ 拍号（单独搜索）。
BandHeader detect_band_header(const Gray& gray, double cut, const std::vector<float>& lines,
                              double deg, const SkeletonThresholds& thresholds,
                              bool extend_with_fallback, int x_left) {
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
    const double fallback_pad = thresholds.header.band_pad_deg;
    const double fallback_window = thresholds.header.window_deg;
    const int fallback_right =
        fallback_header_right(gray, cut, x_left, staff_top, staff_bottom, deg, lines,
                              thresholds, true, fallback_pad, fallback_window);
    // header 窗覆盖谱号+调号；拍号（尤其 4 升号 + 6/8）可能落在窗外，再留一个
    // 拍号最大字宽，避免 time_unknown 被直接按 4/4 写出。
    const int item_x1 = std::min(
        gray.width,
        std::max(fallback_right, x_left + header_window_px(gray, x_left, deg, thresholds)) +
            static_cast<int>(std::lround(thresholds.header.timesig_run_max_width_deg * deg)) + 3);
    const InkBand band = ink_band(gray, cut, x_left, y0, item_x1, y1, lines,
                                  common::kLineRowPadPx, true);
    if (band.empty()) {
        result.warnings.push_back(
            {"header_invalid", "header band is empty after clipping", std::nullopt});
        return result;
    }
    const std::vector<HeaderItem> items = header_items(band, staff_middle_y);

    // 1) 谱号：该行第一个“宽 + 高”字形；右侧两个小圆点是 F 谱号特征。
    // 视频帧/低分辨率会把“谱号 + 冒号 + 调号”粘成一个宽列段，正常宽度闸会跳过它，
    // 接着误把调号簇当谱号。这里对超宽列段再找一次“谱号实体块”（面积大的实心块），
    // 找到就取它当谱号并把调号留在后续链里。
    // 谱号高度下限统一取 thresholds.header.clef_min_height_deg，不再有按视频尺度 ×0.88 的分支；
    // V 视频帧的谱号高度可能贴近该下限（实测约 3.29deg），调这个阈值时要回归 V。
    common::Rect clef_component_box;
    const int clef_index = find_clef_index(band, items, deg, thresholds, clef_component_box);
    resolve_band_clef(gray, cut, lines, staff_top, staff_bottom, deg, thresholds, band, items,
                      clef_index, clef_component_box, result);

    // 2) header 字形链：谱号右侧连续字形；遇到大间隙/小节线形/内容字形就停。
    //    调号、拍号都在这个链内，但各自独立识别（拍号不依赖调号是否成功）。
    const int chain_end =
        header_chain_end(items, band, clef_index, staff_top, staff_bottom, deg, thresholds);
    const BandKeyChain chain =
        scan_band_key_chain(band, items, clef_index, chain_end, deg, thresholds, result);

    // 3) 拍号：链内第一个“上下 split 的宽字形”；数字模板识别拍数/拍值。
    const int timesig_right =
        resolve_band_time_right(gray, cut, lines, staff_top, staff_bottom, deg, thresholds, band,
                                items, clef_index, chain.timesig_index, staff_middle_y, result);
    result.time_right = std::max(0, timesig_right);

    resolve_band_key(chain.kinds, thresholds, result);

    resolve_band_header_right(gray, deg, thresholds, items, clef_index, chain.key_right,
                              timesig_right, extend_with_fallback, fallback_right, result);
    return result;
}

}  // namespace

SystemHeader detect_system_header(const Gray& gray, const SystemCore& system, double cut,
                                  const SkeletonThresholds& thresholds) {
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
    const bool extend_with_fallback = staff_rows.size() > 1;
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
            detect_band_header(gray, cut, *staff_rows[index].lines, deg, thresholds,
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
        row_header.header_string_right = band_header.header_string_right;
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
