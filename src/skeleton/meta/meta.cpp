#include "../internal/header.hpp"
#include "../internal/image.hpp"
#include "../internal/system_detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "meta_internal.hpp"
#include "../system/common.hpp"

namespace aiaomr::skeleton::detail {
namespace {

// T20：旧 F 路径失败时重建 header 带的擦线半径。谱线半厚约 0.09deg（deg20 时 ~2px）+
// 行位精修残边，0.12*deg（deg20→2px）；只在原路径 unknown 时启用，不改正常 bass 路径。
constexpr double kHeaderClefFallbackEraseDeg = 0.12;
// 回退 F 谱号候选高度下限：T01 bass 原型高 3.402–3.471deg；深擦线 ±2px 在 deg≈20 时可裁掉
// 约 0.2deg（p12 system4 bass body 实测 3.15–3.2deg，低于常规 3.3 门）。回退仍必须 F 圆点
// ≥2 才认，故放宽到 3.0deg；常规路径仍用 clef_min_height_deg=3.3。
constexpr double kFallbackClefMinHeightDeg = 3.0;
// treble 5♯ 的最高调号字形（G♯ 槽 −0.5deg，bbox 半高约 1.0deg）会伸到顶线上方
// ~1.5deg；header band_pad_deg=0.7 会把它裁成 h≈1.57deg 的矮块（key geometry 门
// 1.8 拒掉），调号只读到前两个。1.7deg：覆盖实测的 1.5deg，同时仍在谱号上方印刷
// 小节号（底缘距顶线 ~1.9deg）之下。
constexpr double kTrebleKeyBandPadDeg = 1.7;

// 高谱号带候选框 → 标准 header 链的 item 下标（取 x 重叠最大者）：treble 谱号可能因残线与
// 左边线/括号粘成超宽 item 而未被 find_clef_index 选中，但链式调号/拍号仍要从它右侧开始。
int clef_item_index_for_box(const std::vector<HeaderItem>& items, const common::Rect& box) {
    int best = -1;
    int best_overlap = 0;
    for (std::size_t index = 0; index < items.size(); ++index) {
        const int overlap =
            std::min(items[index].abs_x1, box.x1()) - std::max(items[index].abs_x0, box.x);
        if (overlap > best_overlap) {
            best_overlap = overlap;
            best = static_cast<int>(index);
        }
    }
    return best;
}

// 检测一条 staff 行：谱号 → 调号（只在该行谱带内）→ 拍号（单独搜索）。
BandHeader detect_band_header(const Gray& gray, double cut, const std::vector<float>& lines,
                              double deg, const SkeletonThresholds& thresholds,
                              bool extend_with_fallback, int x_left) {
    BandHeader result;
    const double staff_top = lines.front();
    const double staff_bottom = lines.back();
    const int staff_middle_y =
        lines.size() >= 3 ? static_cast<int>(std::lround(lines[lines.size() / 2]))
                          : static_cast<int>(std::lround((staff_top + staff_bottom) / 2.0));
    const int y0 = static_cast<int>(std::lround(
        staff_top - std::max(thresholds.header.band_pad_deg, kTrebleKeyBandPadDeg) * deg));
    const int y1 =
        static_cast<int>(std::lround(staff_bottom + thresholds.header.band_pad_deg * deg)) + 1;
    const double fallback_pad = thresholds.header.band_pad_deg;
    const double fallback_window = thresholds.header.window_deg;
    const int fallback_right =
        fallback_header_right(gray, cut, x_left, staff_top, staff_bottom, deg, lines, thresholds,
                              true, fallback_pad, fallback_window);
    // header 窗覆盖谱号+调号；拍号（尤其 4 升号 + 6/8）可能落在窗外，再留一个
    // 拍号最大字宽，避免 time_unknown 被直接按 4/4 写出。
    const int item_x1 = std::min(
        gray.width,
        std::max(fallback_right, x_left + header_window_px(gray, x_left, deg, thresholds)) +
            static_cast<int>(std::lround(thresholds.header.timesig_run_max_width_deg * deg)) + 3);
    InkBand band = ink_band(gray, cut, x_left, y0, item_x1, y1, lines, common::kLineRowPadPx, true);
    if (band.empty()) {
        result.warnings.push_back(
            {"header_invalid", "header band is empty after clipping", std::nullopt});
        return result;
    }
    std::vector<HeaderItem> items = header_items(band, staff_middle_y);

    // 1) 谱号：该行第一个“宽 + 高”字形；右侧两个小圆点是 F 谱号特征。
    // 视频帧/低分辨率会把“谱号 + 冒号 + 调号”粘成一个宽列段，正常宽度闸会跳过它，
    // 接着误把调号簇当谱号。这里对超宽列段再找一次“谱号实体块”（面积大的实心块），
    // 找到就取它当谱号并把调号留在后续链里。
    // 谱号高度下限统一取 thresholds.header.clef_min_height_deg，不再有按视频尺度 ×0.88 的分支；
    // V 视频帧的谱号高度可能贴近该下限（实测约 3.29deg），调这个阈值时要回归 V。
    common::Rect clef_component_box;
    const int clef_index = find_clef_index(band, items, deg, thresholds, clef_component_box);
    const std::size_t clef_warnings_begin = result.warnings.size();
    resolve_band_clef(gray, cut, lines, staff_top, staff_bottom, deg, thresholds, band, items,
                      clef_index, clef_component_box, result);
    int effective_clef_index = clef_index;
    bool override_chain_start = false;
    {
        // T20/T25：F 路径不是可靠优先证据——treble 行紧跟谱号的调号黑块可被圆点扫描
        // 误计（Hello page-01 实测 dots=3）而先判成 bass。每次都用高谱号带 + T02 soft NCC
        // 独立复核；只有 treble 过门才覆盖 F 路径，未过门保留原 warning / unknown（不猜）。
        if (const auto high =
                detect_clef_in_high_band(gray, cut, x_left, item_x1, lines, deg, thresholds);
            high.has_value() && clef_match_is_treble(*high, thresholds)) {
            result.clef = Clef::kTreble;
            result.clef_explicit = true;
            result.clef_box = high->box;
            // 原 resolve_band_clef 的“无谱号/缺圆点”warning 只属于 F 路径，treble 已确认时清掉。
            result.warnings.erase(result.warnings.begin() +
                                      static_cast<std::ptrdiff_t>(clef_warnings_begin),
                                  result.warnings.end());
            if (effective_clef_index < 0) {
                effective_clef_index = clef_item_index_for_box(items, high->box);
            }
            override_chain_start = true;
        }
    }
    // T20：F 路径在低分辨率/多 staff 页可能失败：谱线残边把“左括号 + 谱号 + 调号”粘成
    // 超宽 item（p12 system2 bass 实测 5.25deg），find_clef_index 找不到谱号、圆点扫描的
    // 起点也不对。此时按 deg 推导的擦线半径重建 header 带再试一次 F 路径（只在旧路径
    // unknown 时走，已有 bass 页行为不变；treble 已由高谱号带覆盖）。
    if (result.clef == Clef::kUnknown) {
        const int fallback_pad =
            std::max(common::kLineRowPadPx,
                     static_cast<int>(std::lround(kHeaderClefFallbackEraseDeg * deg)));
        if (fallback_pad > common::kLineRowPadPx) {
            const InkBand deep_band =
                ink_band(gray, cut, x_left, y0, item_x1, y1, lines, fallback_pad, true);
            if (!deep_band.empty()) {
                const std::vector<HeaderItem> deep_items = header_items(deep_band, staff_middle_y);
                common::Rect deep_component_box;
                SkeletonThresholds fallback_thresholds = thresholds;
                fallback_thresholds.header.clef_min_height_deg =
                    std::min(thresholds.header.clef_min_height_deg, kFallbackClefMinHeightDeg);
                const int deep_index = find_clef_index(deep_band, deep_items, deg,
                                                       fallback_thresholds, deep_component_box);
                BandHeader deep_result;
                resolve_band_clef(gray, cut, lines, staff_top, staff_bottom, deg, thresholds,
                                  deep_band, deep_items, deep_index, deep_component_box,
                                  deep_result);
                if (deep_result.clef == Clef::kBass) {
                    result.clef = Clef::kBass;
                    result.clef_explicit = true;
                    result.clef_box = deep_result.clef_box;
                    result.warnings = std::move(deep_result.warnings);
                    band = deep_band;
                    items = deep_items;
                    effective_clef_index = deep_index;
                    override_chain_start = true;
                }
            }
        }
    }

    // 2) header 字形链：谱号右侧连续字形；遇到大间隙/小节线形/内容字形就停。
    //    调号、拍号都在这个链内，但各自独立识别（拍号不依赖调号是否成功）。
    const int clef_chain_right =
        override_chain_start && !result.clef_box.empty() ? result.clef_box.x1() : 0;
    const int chain_end = header_chain_end(items, band, effective_clef_index, clef_chain_right,
                                           staff_top, staff_bottom, deg, thresholds);
    const BandKeyChain chain = scan_band_key_chain(gray, cut, band, items, effective_clef_index,
                                                   chain_end, lines, deg, thresholds, result);

    // 3) 拍号：链内第一个“上下 split 的宽字形”；数字模板识别拍数/拍值。
    const int timesig_right = resolve_band_time_right(
        gray, cut, lines, staff_top, staff_bottom, deg, thresholds, band, items,
        effective_clef_index, chain.timesig_index, staff_middle_y, result);
    result.time_right = std::max(0, timesig_right);

    resolve_band_key(chain.kinds, thresholds, result);
    // CP5-B：C 大调无调号页——仅当 clef 明确读出、拍号也明确读出、且 key 区没有任何候选
    // （被线位/紧贴符头/临时号门剔除的正文不算候选；模板未过/宽簇分解失败才算）时返回已知
    // fifths=0。有候选但未过门保持 unknown，不猜 0；模糊调号不会被当 C 大调。
    if (chain.kinds.empty() && !chain.uncertain_candidate && result.clef_explicit &&
        result.time_explicit) {
        result.key_fifths = 0;
        result.key_explicit = true;
    }

    resolve_band_header_right(gray, deg, thresholds, items, effective_clef_index, chain.key_right,
                              timesig_right, extend_with_fallback, fallback_right, result);
    return result;
}

} // namespace

SystemHeader detect_system_header(const Gray& gray, const SystemCore& system, double cut,
                                  const SkeletonThresholds& thresholds) {
    SystemHeader header;
    if (gray.empty() || system.staff_lines.size() < 2 || system.deg <= 0.0f) {
        header.warnings.push_back(
            {"header_invalid", "system has no decodable staff lines or deg", std::nullopt});
        return header;
    }
    const double deg = system.deg;
    const int x_left = staff_left_edge(
        gray, cut, system.staff_lines,
        std::max(1,
                 static_cast<int>(std::lround(thresholds.header.left_run_min_deg * system.deg))));
    struct StaffRowRef {
        int row_index{0};
        const std::vector<float>* lines{nullptr};
    };
    std::vector<StaffRowRef> staff_rows;
    for (std::size_t index = 0; index < system.rows.size(); ++index) {
        const SystemRow& row = system.rows[index];
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            staff_rows.push_back(StaffRowRef{static_cast<int>(index), &row.lines});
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
        // T20：首 staff 行 deg = purify system deg（单 staff 系统与旧行为逐位一致）；其余行用
        // 自身谱线间距（多 staff 系统里行距可不同，统一 deg 会把后续行的谱号几何判错）。
        // CP5-B：行组里若混入多块谱线（aitsura 首系统：5 线谱 + 4 线附属块合成 9 行行），
        // header 只取最上面的连续 5 线谱块；否则 band 跨两块、列 run 把谱号/拍号粘成巨块
        // （4/4 读不出、clef_box 伸到 time 区）。>5 行的行用该谱块线距作 row_deg。
        const std::vector<float>& row_lines = *staff_rows[index].lines;
        const bool multi_block = row_lines.size() > 5;
        std::vector<float> staff_block;
        const std::vector<float>* header_lines = &row_lines;
        double row_deg = index == 0 ? deg : row_median_deg(row_lines, deg);
        if (multi_block) {
            staff_block.assign(row_lines.begin(), row_lines.begin() + 5);
            header_lines = &staff_block;
            row_deg = row_median_deg(staff_block, deg);
        }
        const BandHeader band_header = detect_band_header(gray, cut, *header_lines, row_deg,
                                                          thresholds, extend_with_fallback, x_left);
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

} // namespace aiaomr::skeleton::detail
