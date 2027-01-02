#include "../internal/header.hpp"
#include "../internal/image.hpp"
#include "../internal/system_detect.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "meta_internal.hpp"
#include "../system/common.hpp"

// 逐小节签名字形（调号/谱号/拍号）：
// - header 的谱号/调号/拍号由 meta.cpp 检测，这里只把它的字形框转成 SignatureGlyph；
// - 系统内小节线后的换调/换谱号/换拍号在本文件逐格扫描、记录字形框，供 measure_cells
//   左缘裁切和 review 使用。判不准（几何过但读数不过闸）一律不出字形、不裁。

namespace aiaomr::skeleton::detail {
namespace {

constexpr double kSignatureWindowDeg = 6.0;

struct StaffRowRef {
    int row_index{0};
    const std::vector<float>* lines{nullptr};
};

std::vector<StaffRowRef> staff_rows_of(const SystemCore& system) {
    std::vector<StaffRowRef> rows;
    for (std::size_t index = 0; index < system.rows.size(); ++index) {
        const SystemRow& row = system.rows[index];
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            rows.push_back({static_cast<int>(index), &row.lines});
        }
    }
    if (rows.empty() && system.staff_lines.size() >= 2) {
        rows.push_back({0, &system.staff_lines});
    }
    return rows;
}

common::Rect item_page_box(const InkBand& band, const HeaderItem& item) {
    return common::Rect{item.abs_x0, band.origin_y + item.run.top, item.run.width(),
                        item.run.bottom - item.run.top + 1};
}

struct ClefDotScan {
    int count{0};
    int right{0}; // 最右圆点的页面 x；0=没有
};

// F 谱号靠右侧小圆点对确认；没有点对就不认（宁可不裁也不猜谱号）。
ClefDotScan scan_clef_dots(const Gray& gray, double cut, int clef_right, double staff_top,
                           double staff_bottom, const std::vector<float>& lines, double deg,
                           const SkeletonThresholds& thresholds) {
    ClefDotScan scan;
    const int x0 = clef_right + 1;
    const int x1 = std::min(
        gray.width,
        clef_right + static_cast<int>(std::lround(thresholds.header.clef_dot_reach_deg * deg)));
    if (x1 <= x0) {
        return scan;
    }
    const int y0 = static_cast<int>(std::lround(staff_top));
    const int y1 = static_cast<int>(std::lround(staff_bottom)) + 1;
    const InkBand dots = ink_band(gray, cut, x0, y0, x1, y1, lines);
    for (const GlyphComponent& component : glyph_components(dots)) {
        const double width_deg = static_cast<double>(component.width) / deg;
        const double height_deg = static_cast<double>(component.height) / deg;
        if (width_deg > thresholds.header.clef_dot_max_deg ||
            height_deg > thresholds.header.clef_dot_max_deg ||
            height_deg < thresholds.header.clef_dot_min_height_deg) {
            continue;
        }
        if (component.area <
            static_cast<int>(std::lround(thresholds.header.clef_dot_min_area_deg2 * deg * deg))) {
            continue;
        }
        ++scan.count;
        scan.right = std::max(scan.right, dots.origin_x + component.x + component.width - 1);
    }
    return scan;
}

// 拍号数字模板在 V 视频帧上常读不出（笔迹糊成一块），但系统首格的拍号结构可靠：
// 上半、下半各有一个数字块，中心 x 对齐，中间有一条横向空白缝。
// 用列投影验证这个结构，确认后只负责裁切（不猜拍数）。
std::optional<SignatureGlyph> time_signature_from_components(const InkBand& band,
                                                             const HeaderItem& item,
                                                             int staff_middle_y, double deg,
                                                             int row_index) {
    const int middle = staff_middle_y - band.origin_y;
    const int gap_rows = std::max(1, static_cast<int>(std::lround(0.3 * deg)));
    const int glyph_top = item.glyph_top >= 0 ? item.glyph_top : item.run.top;
    const int glyph_bottom = item.glyph_bottom >= 0 ? item.glyph_bottom : item.run.bottom;
    const double item_height_deg = static_cast<double>(glyph_bottom - glyph_top + 1) / deg;
    if (item_height_deg < 3.0) {
        return std::nullopt;
    }
    int columns = 0;
    int top_columns = 0;
    int bottom_columns = 0;
    int separator_columns = 0;
    for (int x = item.run.x0; x <= item.run.x1; ++x) {
        bool top = false;
        bool bottom = false;
        bool mid = false;
        for (int y = glyph_top; y <= glyph_bottom; ++y) {
            if (band.at_without_line_rows(x, y) == 0) {
                continue;
            }
            if (y < middle - gap_rows) {
                top = true;
            } else if (y > middle + gap_rows) {
                bottom = true;
            } else {
                mid = true;
            }
        }
        ++columns;
        top_columns += top ? 1 : 0;
        bottom_columns += bottom ? 1 : 0;
        separator_columns += mid ? 0 : 1;
    }
    if (columns <= 0) {
        return std::nullopt;
    }
    const double top_frac = static_cast<double>(top_columns) / columns;
    const double bottom_frac = static_cast<double>(bottom_columns) / columns;
    const double separator_frac = static_cast<double>(separator_columns) / columns;
    // 两个上下叠的数字：上下都有墨、宽度相当、中间留缝。
    // 符干+符头是“上细下粗”，中间被符干穿过 → 上下覆盖率差大或中心有墨。
    if (top_frac < 0.40 || bottom_frac < 0.40 ||
        std::max(top_frac, bottom_frac) > 2.2 * std::min(top_frac, bottom_frac) ||
        separator_frac < 0.20) {
        return std::nullopt;
    }
    SignatureGlyph glyph;
    glyph.row_index = row_index;
    glyph.kind = SignatureKind::kTime;
    glyph.box = item_page_box(band, item);
    glyph.beats = 0;
    glyph.beat_type = 0;
    glyph.confidence = 0.4;
    return glyph;
}

// 视频帧/低分辨率会把整串调号（4 个升号）在列投影上粘成一段宽字形，宽/高像拍号；
// 这里按连通域把它拆回单个升降号：尺寸落在调号带内、横向并排（拍号数字是上下叠、
// 中心 x 重合 → 否决）。只用于裁切与复核，读不准时 fifths=0（不猜调）。
std::optional<SignatureGlyph> key_cluster_glyph(const InkBand& band, const HeaderItem& item,
                                                const std::vector<float>& lines, double deg,
                                                const SkeletonThresholds& thresholds,
                                                int row_index) {
    std::vector<GlyphComponent> comps;
    for (const GlyphComponent& component : glyph_components(band)) {
        const int component_x0 = component.x;
        const int component_x1 = component.x + component.width - 1;
        if (component_x0 < item.run.x0 || component_x1 > item.run.x1) {
            continue;
        }
        const int page_top = band.origin_y + component.y;
        const int page_bottom = page_top + component.height - 1;
        if (page_top < static_cast<int>(std::lround(lines.front() -
                                                    thresholds.header.item_staff_tol_deg * deg)) ||
            page_bottom > static_cast<int>(std::lround(
                              lines.back() + thresholds.header.item_staff_tol_deg * deg))) {
            continue;
        }
        const double width_deg = static_cast<double>(component.width) / deg;
        const double height_deg = static_cast<double>(component.height) / deg;
        if (width_deg < thresholds.header.key_run_min_width_deg ||
            width_deg > thresholds.header.key_run_max_width_deg ||
            height_deg <= thresholds.header.key_min_height_deg ||
            height_deg > thresholds.header.key_max_height_deg) {
            continue;
        }
        comps.push_back(component);
    }
    if (comps.empty() || comps.size() > 8) {
        return std::nullopt;
    }
    std::stable_sort(
        comps.begin(), comps.end(),
        [](const GlyphComponent& left, const GlyphComponent& right) { return left.x < right.x; });
    // 拍号数字是上下叠放：中心 x 基本重合；调号是横向并排（x 中心逐个右移）。
    const double min_dx = std::max(1.0, 0.25 * deg);
    for (std::size_t index = 1; index < comps.size(); ++index) {
        const double prev_center =
            static_cast<double>(comps[index - 1].x) + comps[index - 1].width / 2.0;
        const double center = static_cast<double>(comps[index].x) + comps[index].width / 2.0;
        if (center - prev_center < min_dx) {
            return std::nullopt;
        }
    }
    int sharps = 0;
    int flats = 0;
    bool unknown = false;
    int min_x = comps.front().x;
    int max_x = comps.front().x + comps.front().width - 1;
    int min_y = comps.front().y;
    int max_y = comps.front().y + comps.front().height - 1;
    for (const GlyphComponent& component : comps) {
        const ColumnRun run{component.x, component.x + component.width - 1, component.y,
                            component.y + component.height - 1};
        const std::vector<AccidentalKind> kinds =
            stroke_kinds(glyph_strokes(band, run, deg, thresholds), deg, thresholds);
        if (kinds.empty()) {
            unknown = true;
        }
        for (const AccidentalKind kind : kinds) {
            if (kind == AccidentalKind::kSharp) {
                ++sharps;
            } else {
                ++flats;
            }
        }
        min_x = std::min(min_x, component.x);
        max_x = std::max(max_x, component.x + component.width - 1);
        min_y = std::min(min_y, component.y);
        max_y = std::max(max_y, component.y + component.height - 1);
    }
    SignatureGlyph glyph;
    glyph.row_index = row_index;
    glyph.kind = SignatureKind::kKey;
    glyph.box = common::Rect{band.origin_x + min_x, band.origin_y + min_y, max_x - min_x + 1,
                             max_y - min_y + 1};
    glyph.fifths = (sharps == 0 || flats == 0) ? (sharps > 0 ? sharps : -flats) : 0;
    glyph.confidence = unknown ? 0.4 : 1.0;
    return glyph;
}

// 更粗糙的兜底：整串调号被粘成一个连通域时，按竖笔分布再判一次。
// 时间签名（上下叠的数字）竖笔中心 x 基本同列；调号竖笔横向铺开（x 跨度 ≥1.2deg）。
// 这里只负责裁切，fifths 不硬猜（0=不可读）。
std::optional<SignatureGlyph> stroke_key_cluster(const InkBand& band, const HeaderItem& item,
                                                 double deg, const SkeletonThresholds& thresholds,
                                                 int row_index) {
    const std::vector<Stroke> strokes = glyph_strokes(band, item.run, deg, thresholds);
    if (strokes.empty() || strokes.size() > 14) {
        return std::nullopt;
    }
    float min_center = strokes.front().center_x;
    float max_center = strokes.front().center_x;
    for (const Stroke& stroke : strokes) {
        // 调号升降号的竖笔高度应落在调号字形高度带内（≥ key_min_height_deg）。首格内容里
        // 符梁贴谱表顶时，裁进谱带的“符干+符梁”块也能给出横跨 ≥1.2deg 的两根竖笔，但竖笔
        // 只有谱带内那一段（实测 1.6deg < 1.8deg）；按单笔高度排除这类内容块。
        const double stroke_height_deg = static_cast<double>(stroke.bottom - stroke.top + 1) / deg;
        if (stroke_height_deg < thresholds.header.key_min_height_deg) {
            return std::nullopt;
        }
        min_center = std::min(min_center, stroke.center_x);
        max_center = std::max(max_center, stroke.center_x);
    }
    if (static_cast<double>(max_center - min_center) < 1.2 * deg) {
        return std::nullopt;
    }
    SignatureGlyph glyph;
    glyph.row_index = row_index;
    glyph.kind = SignatureKind::kKey;
    glyph.box = item_page_box(band, item);
    glyph.fifths = 0;
    glyph.confidence = 0.4;
    return glyph;
}

std::vector<SignatureGlyph> scan_row(const Gray& gray, double cut, const StaffRowRef& row,
                                     const common::Rect& box, double deg,
                                     const SkeletonThresholds& thresholds, bool first_measure) {
    std::vector<SignatureGlyph> glyphs;
    const std::vector<float>& lines = *row.lines;
    const int y0 =
        static_cast<int>(std::lround(lines.front() - thresholds.header.band_pad_deg * deg));
    const int y1 =
        static_cast<int>(std::lround(lines.back() + thresholds.header.band_pad_deg * deg)) + 1;
    const double window_deg =
        std::min(static_cast<double>(header_window_px(gray, box.x, deg, thresholds)),
                 kSignatureWindowDeg * deg);
    const int window_px = std::max(2, static_cast<int>(std::lround(window_deg)));
    const int x0 = std::max(0, box.x);
    const int x1 = std::min(box.x1() - 1, box.x + window_px);
    if (x1 - x0 < 3) {
        return glyphs;
    }
    const InkBand band = ink_band(gray, cut, x0, y0, x1, y1, lines);
    if (band.empty()) {
        return glyphs;
    }
    const int middle = lines.size() >= 3
                           ? static_cast<int>(std::lround(lines[lines.size() / 2]))
                           : static_cast<int>(std::lround((lines.front() + lines.back()) / 2.0));
    const std::vector<HeaderItem> items = header_items(band, middle, deg, -1, /*refine=*/false);
    if (items.empty()) {
        return glyphs;
    }
    const double start_gap = thresholds.header.start_gap_deg * deg;
    if (static_cast<double>(items.front().abs_x0 - x0) > start_gap) {
        return glyphs; // 首字形离格首太远：是内容不是签名
    }
    bool clef_done = false;
    bool time_done = false;
    bool key_seen = false;
    std::vector<KeyGlyphKind> key_kinds;
    common::Rect key_box;
    // 粘连调号簇（视频帧常见）：连通域/竖笔两次兜底；只裁切，fifths 不硬猜。
    const auto try_key_cluster = [&](const HeaderItem& item, double width_deg) -> bool {
        if (!first_measure || key_seen || width_deg <= thresholds.header.key_run_max_width_deg) {
            return false;
        }
        if (accidental_has_tight_head(gray, cut, lines, item,
                                      static_cast<double>(band.origin_y) +
                                          static_cast<double>(item.run.top + item.run.bottom) / 2.0,
                                      deg, thresholds)) {
            return false; // 音符临时号（紧贴同 y 符头），不是调号
        }
        if (const auto cluster =
                key_cluster_glyph(band, item, lines, deg, thresholds, row.row_index);
            cluster.has_value()) {
            glyphs.push_back(*cluster);
            key_seen = true;
            return true;
        }
        if (const auto cluster = stroke_key_cluster(band, item, deg, thresholds, row.row_index);
            cluster.has_value()) {
            glyphs.push_back(*cluster);
            key_seen = true;
            return true;
        }
        return false;
    };
    int cursor = x0 - 1;
    for (std::size_t item_index = 0; item_index < items.size(); ++item_index) {
        const HeaderItem& item = items[item_index];
        const double gap = static_cast<double>(item.abs_x0 - cursor);
        if (cursor >= x0 && gap > thresholds.header.join_gap_deg * deg) {
            break;
        }
        cursor = item.abs_x1;
        const double width_deg = static_cast<double>(item.run.width()) / deg;
        const double height_deg = static_cast<double>(item.run.bottom - item.run.top + 1) / deg;
        const int raw_top = item.raw_top >= 0 ? item.raw_top : item.run.top;
        const int raw_bottom = item.raw_bottom >= 0 ? item.raw_bottom : item.run.bottom;
        const double clef_height_deg = static_cast<double>(raw_bottom - raw_top + 1) / deg;
        const double page_top = band.origin_y + item.run.top;
        const double page_bottom = band.origin_y + item.run.bottom;
        // 谱号圆点等小字形：跳过硬塞但允许继续链。
        if (width_deg < thresholds.header.key_run_min_width_deg &&
            height_deg < thresholds.header.key_min_height_deg) {
            continue;
        }
        // T20：gClef 高约 7.2deg，标准谱带里会被截断并“伸出谱表带”；先试高谱号带 soft NCC
        // （与 header 同一分类器 + 同一门），过门即记 treble，再走旧 F 圆点/调号/拍号链。
        if (!clef_done && width_deg >= thresholds.header.clef_min_width_deg &&
            width_deg <= thresholds.header.clef_max_width_deg &&
            clef_height_deg >= thresholds.header.clef_min_height_deg) {
            const auto high = detect_clef_in_high_band(gray, cut, item.abs_x0, item.abs_x1 + 1,
                                                       lines, deg, thresholds);
            if (high.has_value() && clef_match_is_treble(*high, thresholds)) {
                SignatureGlyph glyph;
                glyph.row_index = row.row_index;
                glyph.kind = SignatureKind::kClef;
                glyph.box = high->box;
                glyph.clef = Clef::kTreble;
                glyph.confidence = 1.0;
                glyphs.push_back(glyph);
                clef_done = true;
                continue;
            }
        }
        // 调号字形（尤其 ♮/♭ 首位 B）可伸出谱表下缘 >item_staff_tol_deg；header band 本来
        // 就给 band_pad_deg 余量。key 几何的格首字形用 band_pad 判，别的仍是 item_staff_tol。
        const bool key_geometry = first_measure &&
                                  width_deg >= thresholds.header.key_run_min_width_deg &&
                                  width_deg <= thresholds.header.key_run_max_width_deg &&
                                  height_deg > thresholds.header.key_min_height_deg &&
                                  height_deg <= thresholds.header.key_max_height_deg;
        const double staff_pad_deg =
            key_geometry ? thresholds.header.band_pad_deg : thresholds.header.item_staff_tol_deg;
        if (page_top < lines.front() - staff_pad_deg * deg ||
            page_bottom > lines.back() + staff_pad_deg * deg) {
            // 调号簇可能整体略高出谱表带（各升号纵向错开），先按簇兜底，再判内容。
            if (try_key_cluster(item, width_deg)) {
                continue;
            }
            break; // 伸出谱表带：内容字形
        }
        // 格首的小节线列（细竖线；检测高度常只有 3–4deg）不是签名：跳过继续，不能断链。
        if (width_deg < thresholds.header.barline_like_width_deg &&
            static_cast<double>(item.abs_x0 - x0) <= std::max(2.0, 0.4 * deg)) {
            continue;
        }
        if (width_deg >= thresholds.header.barline_like_width_deg &&
            height_deg >= thresholds.header.barline_like_height_deg) {
            break; // 粗小节线
        }
        if (!time_done && is_timesig_geometry(item, deg, thresholds, true)) {
            const TimesigGlyph read = read_timesig_glyph(band, item, middle, deg, thresholds);
            if (!read.digits_ok || read.confidence < thresholds.header.change_digit_accept) {
                // 几何像拍号但数字读不出：可能是视频帧粘成一列的调号簇，先按簇试一次。
                if (try_key_cluster(item, width_deg)) {
                    continue;
                }
                // 系统首格的上下叠数字块：结构确认后按拍号裁掉。header 切线可能已经把
                // 谱号/调号裁走，所以这里不再依赖本窗口里见过 clef/key。
                // 拍数读不出就留 0（review 画 T?），不猜拍数。
                if (first_measure) {
                    if (const auto glyph =
                            time_signature_from_components(band, item, middle, deg, row.row_index);
                        glyph.has_value()) {
                        glyphs.push_back(*glyph);
                        time_done = true;
                        continue;
                    }
                }
                break; // 读数不过闸：不裁
            }
            SignatureGlyph glyph;
            glyph.row_index = row.row_index;
            glyph.kind = SignatureKind::kTime;
            glyph.box = item_page_box(band, item);
            glyph.beats = read.beats;
            glyph.beat_type = read.beat_type;
            glyph.confidence = read.confidence;
            glyphs.push_back(glyph);
            time_done = true;
            continue;
        }
        if (!clef_done && width_deg >= thresholds.header.clef_min_width_deg &&
            width_deg <= thresholds.header.clef_max_width_deg &&
            clef_height_deg >= thresholds.header.clef_min_height_deg) {
            const ClefDotScan dots = scan_clef_dots(gray, cut, item.abs_x1, lines.front(),
                                                    lines.back(), lines, deg, thresholds);
            if (dots.count < 2) {
                break; // 只能确认 F 谱号；其它谱号变化先不裁
            }
            SignatureGlyph glyph;
            glyph.row_index = row.row_index;
            glyph.kind = SignatureKind::kClef;
            glyph.box = item_page_box(band, item);
            // 冒号点对属于谱号：box 包住点，裁切/复核才不会把谱号与点拆开。
            glyph.box.width =
                std::max(glyph.box.x1(), dots.right > 0 ? dots.right + 1 : glyph.box.x1()) -
                glyph.box.x;
            glyph.clef = Clef::kBass;
            glyph.confidence = 1.0;
            glyphs.push_back(glyph);
            clef_done = true;
            continue;
        }
        if (first_measure && !time_done && width_deg >= thresholds.header.key_run_min_width_deg &&
            width_deg <= thresholds.header.key_run_max_width_deg &&
            height_deg > thresholds.header.key_min_height_deg &&
            height_deg <= thresholds.header.key_max_height_deg) {
            // 下一项是可接受的调号/拍号字形时，右邻是下一枚调号/拍号而非符头 → 不跑紧贴门；
            // 否则（临时号后紧跟音头/休止/正文）按紧贴同 y 符头门判为临时号，不进 key。
            bool next_key_or_time = false;
            if (item_index + 1 < items.size()) {
                const HeaderItem& next = items[item_index + 1];
                const double next_w = static_cast<double>(next.run.width()) / deg;
                const double next_h = static_cast<double>(next.run.bottom - next.run.top + 1) / deg;
                if (is_timesig_geometry(next, deg, thresholds, true)) {
                    // 同 header：只认真读出的拍号（band 截断的首音块也可能过拍号几何）。
                    const TimesigGlyph next_glyph =
                        read_timesig_glyph(band, next, middle, deg, thresholds);
                    next_key_or_time =
                        next_glyph.digits_ok &&
                        next_glyph.confidence >= thresholds.header.change_digit_accept;
                } else if (next_w >= thresholds.header.key_run_min_width_deg &&
                           next_w <= thresholds.header.key_run_max_width_deg &&
                           next_h > thresholds.header.key_min_height_deg &&
                           next_h <= thresholds.header.key_max_height_deg &&
                           classify_key_glyph(band, lines, next, deg, thresholds).accepted) {
                    next_key_or_time = true;
                }
            }
            if (!next_key_or_time &&
                accidental_has_tight_head(gray, cut, lines, item,
                                          static_cast<double>(band.origin_y) +
                                              static_cast<double>(item.run.top + item.run.bottom) /
                                                  2.0,
                                          deg, thresholds)) {
                break; // 音符临时号，不是调号
            }
            // T21：与 header 同一 T01/T02 模板门（♯/♭/♮）；旧单笔启发会把符干/♮ 误计。
            const KeyGlyphMatch match = classify_key_glyph(band, lines, item, deg, thresholds);
            if (match.accepted) {
                key_kinds.push_back(match.kind);
                const common::Rect item_box = item_page_box(band, item);
                if (key_box.empty()) {
                    key_box = item_box;
                } else {
                    const int bx0 = std::min(key_box.x, item_box.x);
                    const int by0 = std::min(key_box.y, item_box.y);
                    const int bx1 = std::max(key_box.x1(), item_box.x1());
                    const int by1 = std::max(key_box.y1(), item_box.y1());
                    key_box = common::Rect{bx0, by0, bx1 - bx0, by1 - by0};
                }
                key_seen = true;
                continue;
            }
            if (key_seen) {
                break; // 已有确认调号后的非调号字形（符干等正文）：结束调号段
            }
            break; // 未确认的调号候选：不猜 fifths；宽簇由下方 cluster 兜底处理
        }
        if (try_key_cluster(item, width_deg)) {
            continue;
        }
        break;
    }
    // 只有“窄字形逐个累积”路径才产出这里的 key_box；簇兜底自己已 push。
    if (!key_box.empty() && !key_kinds.empty()) {
        const KeySequenceResult sequence = resolve_key_sequence(key_kinds, thresholds);
        SignatureGlyph glyph;
        glyph.row_index = row.row_index;
        glyph.kind = SignatureKind::kKey;
        glyph.box = key_box;
        // explicit_ok：含 ♮ 换调（仅 ♮ 取消到 0 → 已知 fifths=0，confidence=1.0）；
        // 混合/超上限 → unknown（fifths=0、confidence=0.4；T23 按 <0.5 不当 change）。
        glyph.fifths = sequence.explicit_ok ? sequence.fifths : 0;
        glyph.confidence = sequence.explicit_ok ? 1.0 : 0.4;
        glyphs.push_back(glyph);
    }
    std::stable_sort(glyphs.begin(), glyphs.end(),
                     [](const SignatureGlyph& left, const SignatureGlyph& right) {
                         return left.box.x < right.box.x;
                     });
    return glyphs;
}

} // namespace

std::vector<SignatureGlyph> header_signature_glyphs(const SystemHeader& header) {
    std::vector<SignatureGlyph> glyphs;
    for (const RowHeader& row : header.rows) {
        if (row.kind != RowKind::kStaff) {
            continue;
        }
        if (!row.clef_box.empty()) {
            SignatureGlyph glyph;
            glyph.row_index = row.row_index;
            glyph.kind = SignatureKind::kClef;
            glyph.box = row.clef_box;
            glyph.clef = row.clef;
            glyph.confidence = row.clef_explicit ? 1.0 : 0.4;
            glyphs.push_back(glyph);
        }
        // 调号不可能压在谱号身上：M31 的 6px“调号框”实际是谱号冒号碎片。
        if (!row.key_box.empty() && !row.clef_box.empty() && row.key_box.x < row.clef_box.x1()) {
            continue;
        }
        if (!row.key_box.empty()) {
            SignatureGlyph glyph;
            glyph.row_index = row.row_index;
            glyph.kind = SignatureKind::kKey;
            glyph.box = row.key_box;
            glyph.fifths = row.key_explicit ? row.key_fifths : 0;
            glyph.confidence = row.key_explicit ? 1.0 : 0.4;
            glyphs.push_back(glyph);
        }
        if (!row.time_box.empty()) {
            SignatureGlyph glyph;
            glyph.row_index = row.row_index;
            glyph.kind = SignatureKind::kTime;
            glyph.box = row.time_box;
            glyph.beats = row.beats;
            glyph.beat_type = row.beat_type;
            glyph.confidence = row.time_explicit ? 1.0 : 0.4;
            glyphs.push_back(glyph);
        }
    }
    return glyphs;
}

std::vector<std::vector<SignatureGlyph>>
detect_measure_signature_glyphs(const Gray& gray, const SystemCore& system,
                                const std::vector<common::Rect>& boxes, double cut,
                                const SkeletonThresholds& thresholds) {
    std::vector<std::vector<SignatureGlyph>> groups(boxes.size());
    if (gray.empty() || boxes.empty() || system.deg <= 0.0f) {
        return groups;
    }
    const std::vector<StaffRowRef> rows = staff_rows_of(system);
    if (rows.empty()) {
        return groups;
    }
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        for (std::size_t row_index = 0; row_index < rows.size(); ++row_index) {
            const StaffRowRef& row = rows[row_index];
            // T20：首 staff 行沿用 purify system deg；其余行按自身线距（同 detect_system_header）。
            const double row_deg =
                row_index == 0 ? system.deg : row_median_deg(*row.lines, system.deg);
            std::vector<SignatureGlyph> glyphs =
                scan_row(gray, cut, row, boxes[box_index], row_deg, thresholds, box_index == 0);
            groups[box_index].insert(groups[box_index].end(), glyphs.begin(), glyphs.end());
        }
        std::stable_sort(groups[box_index].begin(), groups[box_index].end(),
                         [](const SignatureGlyph& left, const SignatureGlyph& right) {
                             if (left.row_index != right.row_index) {
                                 return left.row_index < right.row_index;
                             }
                             return left.box.x < right.box.x;
                         });
        // 视频帧里调号簇常被拆成“宽簇 + 紧邻的单个碎片”：宽簇存在时丢掉紧邻小框，
        // 避免 review 画两个 K? 框、meta 记两条。
        const int small_max = std::max(3, static_cast<int>(std::lround(1.4 * system.deg)));
        const int widen_min = std::max(4, static_cast<int>(std::lround(2.2 * system.deg)));
        std::vector<SignatureGlyph> deduped;
        for (std::size_t index = 0; index < groups[box_index].size(); ++index) {
            const SignatureGlyph& glyph = groups[box_index][index];
            bool absorbed = false;
            if (glyph.kind == SignatureKind::kKey && glyph.box.width < small_max) {
                for (std::size_t other = 0; other < groups[box_index].size(); ++other) {
                    if (other == index) {
                        continue;
                    }
                    const SignatureGlyph& wide = groups[box_index][other];
                    if (wide.kind != SignatureKind::kKey || wide.box.width < widen_min ||
                        wide.row_index != glyph.row_index) {
                        continue;
                    }
                    const int gap = wide.box.x - glyph.box.x1();
                    if (gap >= 0 && gap <= static_cast<int>(std::lround(1.5 * system.deg))) {
                        absorbed = true;
                        break;
                    }
                }
            }
            if (!absorbed) {
                deduped.push_back(glyph);
            }
        }
        groups[box_index] = std::move(deduped);
    }
    return groups;
}

void apply_signature_meta_changes(SkeletonResult& result,
                                  std::span<const SignatureGlyph> measure_glyphs) {
    if (measure_glyphs.empty()) {
        return;
    }
    std::vector<SignatureGlyph> sorted(measure_glyphs.begin(), measure_glyphs.end());
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const SignatureGlyph& left, const SignatureGlyph& right) {
                         if (left.measure != right.measure) {
                             return left.measure < right.measure;
                         }
                         return left.box.x < right.box.x;
                     });
    for (const SignatureGlyph& glyph : sorted) {
        if (glyph.kind == SignatureKind::kClef && glyph.clef != Clef::kUnknown) {
            result.meta.clef_changes.push_back({glyph.measure, glyph.clef});
        } else if (glyph.kind == SignatureKind::kKey && glyph.confidence >= 0.5) {
            // T21：confidence>=0.5 = 模板确认的已知调号（含仅 ♮ 取消到已知 fifths=0）；
            // 0.4 = 未确认/混合 → unknown，不记为 change。
            result.meta.key_changes.push_back({glyph.measure, glyph.fifths, true});
        }
    }
    // header 变更与系统内变更合并后按 measure 排序，去掉与生效值相同的记录。
    std::stable_sort(result.meta.clef_changes.begin(), result.meta.clef_changes.end(),
                     [](const ClefChange& left, const ClefChange& right) {
                         return left.measure < right.measure;
                     });
    std::vector<ClefChange> clef_kept;
    Clef current_clef = result.meta.clef;
    for (const ClefChange& change : result.meta.clef_changes) {
        if (change.clef == Clef::kUnknown || change.clef == current_clef) {
            continue; // 与生效值相同（含 header 已记录过的）不重复记
        }
        clef_kept.push_back(change);
        current_clef = change.clef;
    }
    result.meta.clef_changes = std::move(clef_kept);

    std::stable_sort(result.meta.key_changes.begin(), result.meta.key_changes.end(),
                     [](const KeySignature& left, const KeySignature& right) {
                         return left.measure < right.measure;
                     });
    std::vector<KeySignature> key_kept;
    bool have_key = false;
    int current_fifths = 0;
    if (result.meta.key.has_value()) {
        have_key = true;
        current_fifths = result.meta.key->fifths;
    }
    for (const KeySignature& change : result.meta.key_changes) {
        if (!have_key) {
            result.meta.key = change; // 首个可读调号当生效值
            have_key = true;
            current_fifths = change.fifths;
            continue;
        }
        if (change.fifths == current_fifths) {
            continue;
        }
        key_kept.push_back(change);
        current_fifths = change.fifths;
    }
    result.meta.key_changes = std::move(key_kept);
}

} // namespace aiaomr::skeleton::detail
