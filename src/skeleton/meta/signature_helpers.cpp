#include "../internal/image.hpp"
#include "../internal/header.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "meta_internal.hpp"
#include "stacked_digits.hpp"
#include "../system/common.hpp"

// 签名字形检测的几何 helper（从 measure_signatures.cpp 拆出，保持单文件 <500 行）：
// 字形页面框、F 谱号点对扫描、粘连调号簇的连通域/竖笔兜底。

namespace aiaomr::skeleton::detail {

common::Rect item_page_box(const InkBand& band, const HeaderItem& item) {
    return common::Rect{item.abs_x0, band.origin_y + item.run.top, item.run.width(),
                        item.run.bottom - item.run.top + 1};
}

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

// 和弦/音符前的临时升降号也会出现在小节左缘，形状与调号完全一样。
// 区别在上下文：临时号紧挨着右侧、同一线/间中心高度的符头；调号后面不是这种符头。
// 用页面灰度另取一条右向窄带（header 的原带可能不含右侧内容），命中即当临时号。
bool accidental_has_following_notehead(const Gray& gray, double cut, const HeaderItem& item,
                                       const std::vector<float>& lines, double deg) {
    if (gray.empty() || deg <= 0.0 || lines.size() < 2) {
        return false;
    }
    const int x0 = std::min(gray.width - 1, item.abs_x1 + 1);
    const int x1 = std::min(gray.width, item.abs_x1 + static_cast<int>(std::lround(4.0 * deg)));
    const int y0 = static_cast<int>(std::lround(lines.front() - 0.7 * deg));
    const int y1 = static_cast<int>(std::lround(lines.back() + 0.7 * deg)) + 1;
    if (x1 - x0 < 3 || y1 - y0 < 3) {
        return false;
    }
    const InkBand band = ink_band(gray, cut, x0, y0, x1, y1, lines);
    if (band.empty()) {
        return false;
    }
    const double item_center_y = static_cast<double>(item.run.top + item.run.bottom) / 2.0;
    for (const GlyphComponent& component : glyph_components(band)) {
        const double width_deg = static_cast<double>(component.width) / deg;
        const double height_deg = static_cast<double>(component.height) / deg;
        if (width_deg < 0.55 || width_deg > 2.2 || height_deg < 0.45 || height_deg > 1.5) {
            continue;
        }
        const double aspect = width_deg / height_deg;
        if (aspect < 0.75 || aspect > 1.45) {
            continue; // 整休止/半休止等扁长小条不是符头
        }
        if (static_cast<double>(component.area) < 0.03 * deg * deg) {
            continue;
        }
        // 临时号与所修饰符头在同一线/间（中心 y 几乎相等）；相邻线/间的音符要排除。
        const double center_y =
            static_cast<double>(component.y) + static_cast<double>(component.height) / 2.0;
        if (std::abs(center_y - item_center_y) <= 0.35 * deg) {
            return true;
        }
    }
    return false;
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

BandKeyChain scan_band_key_chain(const Gray& gray, double cut, const InkBand& band,
                                 const std::vector<HeaderItem>& items, int clef_index,
                                 int chain_end, const std::vector<float>& lines, double deg,
                                 const SkeletonThresholds& thresholds, BandHeader& result) {
    BandKeyChain chain;
    if (clef_index < 0 || deg <= 0.0 || lines.size() < 2) {
        return chain;
    }
    const auto union_key_box = [&](const common::Rect& item_box) {
        if (result.key_box.empty()) {
            result.key_box = item_box;
            return;
        }
        const int union_x0 = std::min(result.key_box.x, item_box.x);
        const int union_y0 = std::min(result.key_box.y, item_box.y);
        const int union_x1 = std::max(result.key_box.x1(), item_box.x1());
        const int union_y1 = std::max(result.key_box.y1(), item_box.y1());
        result.key_box = common::Rect{union_x0, union_y0, union_x1 - union_x0, union_y1 - union_y0};
    };
    const auto item_box = [&](const HeaderItem& item) {
        return common::Rect{item.abs_x0, band.origin_y + item.run.top, item.run.width(),
                            item.run.bottom - item.run.top + 1};
    };
    const auto glyph_rel = [&](const HeaderItem& item) {
        return (static_cast<double>(band.origin_y) +
                static_cast<double>(item.run.top + item.run.bottom) / 2.0 - lines.front()) /
               deg;
    };
    const auto near_slot = [&](const HeaderItem& item, double slot) {
        return !std::isnan(slot) &&
               std::abs(glyph_rel(item) - slot) <= thresholds.header.key_slot_tolerance_deg;
    };
    const auto single_key_geometry = [&](const HeaderItem& item) {
        const double width_deg = static_cast<double>(item.run.width()) / deg;
        const double height_deg = static_cast<double>(item.run.bottom - item.run.top + 1) / deg;
        return width_deg >= thresholds.header.key_run_min_width_deg &&
               width_deg <= thresholds.header.key_run_max_width_deg &&
               height_deg > thresholds.header.key_min_height_deg &&
               height_deg <= thresholds.header.key_max_height_deg;
    };
    // 调号序列位置状态：♯/♭ 各自按序位递增；♮ 取消串先定被取消的种类（♭ 或 ♯ 的序位）。
    int sharp_count = 0;
    int flat_count = 0;
    int natural_count = 0;
    int natural_order = -1; // 0 = 取消 ♭；1 = 取消 ♯
    const auto natural_ordinal_ok = [&](const HeaderItem& item, int ordinal, int order) {
        if (order < 0) {
            return near_slot(item, key_natural_slot_deg(result.clef, true, ordinal)) ||
                   near_slot(item, key_natural_slot_deg(result.clef, false, ordinal));
        }
        return near_slot(item, key_natural_slot_deg(result.clef, order == 0, ordinal));
    };
    const auto append_sharp_cluster = [&](const HeaderItem& item, int first_ordinal) {
        const auto cluster =
            decompose_sharp_cluster(band, lines, item, result.clef, deg, thresholds, first_ordinal);
        if (!cluster.has_value()) {
            return false;
        }
        for (int pair = 0; pair < cluster->pairs; ++pair) {
            chain.kinds.push_back(KeyGlyphKind::kSharp);
        }
        sharp_count += cluster->pairs;
        chain.key_right = item.abs_x1;
        union_key_box(cluster->box);
        return true;
    };
    for (std::size_t index = static_cast<std::size_t>(clef_index) + 1;
         index < static_cast<std::size_t>(chain_end); ++index) {
        const HeaderItem& item = items[index];
        const double width_deg = static_cast<double>(item.run.width()) / deg;
        const double height_deg = static_cast<double>(item.run.bottom - item.run.top + 1) / deg;
        const bool single = single_key_geometry(item);
        const bool time_readable = header_timesig_readable(band, item, lines, deg, thresholds);
        // 1) 数字模板可读的拍号优先级最高：即使宽/高略超紧几何带也按模板证据认；
        //    拍号是 header 链最后一项。
        if (time_readable) {
            chain.timesig_index = static_cast<int>(index);
            break;
        }
        // 2) 宽块先按 ♯ 簇结构证据（成对竖笔 + 标准槽位）判断，可从已确认的 sharp 序位
        //    续接（3♯ 被 1px 空列拆成单 F♯ + C♯/G♯ 宽块）。必须早于拍号几何判断：续接
        //    ♯ 块的 2.0×4.2deg bbox 可恰好落进拍号几何带，但数字模板读不出。
        if (!single && width_deg >= thresholds.header.key_cluster_min_width_deg &&
            height_deg >= thresholds.header.key_min_height_deg) {
            if (flat_count == 0 && natural_count == 0 && append_sharp_cluster(item, sharp_count)) {
                continue;
            }
            // 3) 读不出的拍号候选（几何像拍号）→ 按拍号结束链（旧行为：time_uncertain）。
            if (is_timesig_geometry(item, deg, thresholds)) {
                chain.timesig_index = static_cast<int>(index);
                break;
            }
            // 分解失败的宽块：仅紧接 clef 的首个宽块保留旧的 uncertain 兜底；更远的
            // 宽块是正文（gallery bar6 带符尾音符 / seiza m98），不能拉 key_right/裁片。
            const bool first_key =
                chain.kinds.empty() && sharp_count == 0 && flat_count == 0 && natural_count == 0;
            if (first_key) {
                const int clef_right = result.clef_box.empty()
                                           ? items[static_cast<std::size_t>(clef_index)].abs_x1
                                           : result.clef_box.x1();
                if (static_cast<double>(item.abs_x0 - clef_right) / deg <=
                    thresholds.header.join_gap_deg) {
                    chain.uncertain_candidate = true;
                    chain.key_right = item.abs_x1;
                    union_key_box(item_box(item));
                    result.warnings.push_back(
                        {"key_region_uncertain",
                         "wide key-signature cluster not decomposable as sharp pairs; key "
                         "unresolved",
                         std::nullopt});
                    break;
                }
            }
            continue;
        }
        // 窄的读不出的拍号几何候选（旧行为）。
        if (is_timesig_geometry(item, deg, thresholds)) {
            chain.timesig_index = static_cast<int>(index);
            break;
        }
        if (!single) {
            continue; // 谱号圆点等小字形：跳过但不断链
        }
        // T21：调号字形必须过 T01/T02 模板门（binary F1 + 谱线 mask）。
        const KeyGlyphMatch match = classify_key_glyph(band, lines, item, deg, thresholds);

        // MuseScore Leland 的 sharp 与 T01 原型（其它制谱字体）实测只有 .68–.70 / margin .06–.08：
        // 形状门低于 key_match_accept=.80，但 top kind 仍是 sharp 且 margin 过 min_margin。
        // 这时不直接否决：把它作为候选 # 交给后面的线位门（clef + ordinal 槽位）验证；
        // 位置不对仍会 break，不会只凭弱形状收假调号。
        const bool weak_sharp_candidate = match.kind == KeyGlyphKind::kSharp &&
                                          match.margin >= thresholds.header.key_match_min_margin;
        if (!match.accepted && !weak_sharp_candidate) {
            // 已有确认调号后的非调号字形（符干/符梁等正文）：断链，不扩 key_box/key_right
            // （night_dancer/tenshi 回归：符干不进 key_box/clef_key_right）。
            if (!chain.kinds.empty()) {
                break;
            }
            // 模板未过：保留旧竖笔兜底仅用于切线/告警，不猜 fifths；不适用「无候选即已知 C」。
            chain.uncertain_candidate = true;
            if (!glyph_strokes(band, item.run, deg, thresholds).empty()) {
                chain.key_right = item.abs_x1;
                union_key_box(item_box(item));
            }
            result.warnings.push_back({"key_region_uncertain",
                                       "key-signature glyph did not match sharp/flat/natural "
                                       "prototypes; key unresolved",
                                       std::nullopt});
            break;
        }
        // 下一项是合法调号延续或拍号时，右邻墨迹是调号/拍号而非符头 → 不跑紧贴符头门。
        bool next_is_key_or_time = false;
        bool next_is_time = false;
        if (index + 1 < static_cast<std::size_t>(chain_end)) {
            const HeaderItem& next = items[index + 1];
            const bool next_time_readable =
                header_timesig_readable(band, next, lines, deg, thresholds);
            const double next_width_deg = static_cast<double>(next.run.width()) / deg;
            const double next_height_deg =
                static_cast<double>(next.run.bottom - next.run.top + 1) / deg;
            if (next_time_readable) {
                next_is_time = true;
            } else if (match.kind == KeyGlyphKind::kSharp && flat_count == 0 &&
                       natural_count == 0 && !single_key_geometry(next) &&
                       next_width_deg >= thresholds.header.key_cluster_min_width_deg &&
                       next_height_deg >= thresholds.header.key_min_height_deg &&
                       decompose_sharp_cluster(band, lines, next, result.clef, deg, thresholds,
                                               sharp_count + 1)
                           .has_value()) {
                // 下一个是续接 ♯ 簇（如单 F♯ 后的 C♯+G♯ 宽块）：它是调号，不是紧贴符头。
                next_is_key_or_time = true;
            } else if (is_timesig_geometry(next, deg, thresholds)) {
                // 几何像拍号还不够：tenkyuu sys7 的 band 在 x372 截断，首音（hollow 头+
                // 符梁）被裁成 w1.93×h3.90 的 split 块恰好过拍号几何；若据此跳过紧贴符头
                // 门，假 ♭ 就混进调号。只认数字模板真读出且过 accept 的拍号（go_go 4♭→time、
                // parade 2♯→4/4 都读得出）。
                const int middle =
                    lines.size() >= 3
                        ? static_cast<int>(std::lround(lines[lines.size() / 2]))
                        : static_cast<int>(std::lround((lines.front() + lines.back()) / 2.0));
                const TimesigGlyph next_glyph =
                    read_timesig_glyph(band, next, middle, deg, thresholds);
                next_is_time = next_glyph.digits_ok &&
                               next_glyph.confidence >= thresholds.header.change_digit_accept;
            } else if (single_key_geometry(next)) {
                const KeyGlyphMatch next_match =
                    classify_key_glyph(band, lines, next, deg, thresholds);
                if (next_match.accepted) {
                    if (next_match.kind == KeyGlyphKind::kSharp) {
                        next_is_key_or_time = key_glyph_position_ok(
                            result.clef, lines, deg, band.origin_y, KeyGlyphKind::kSharp,
                            sharp_count + (match.kind == KeyGlyphKind::kSharp ? 1 : 0), next,
                            thresholds);
                    } else if (next_match.kind == KeyGlyphKind::kFlat) {
                        next_is_key_or_time = key_glyph_position_ok(
                            result.clef, lines, deg, band.origin_y, KeyGlyphKind::kFlat,
                            flat_count + (match.kind == KeyGlyphKind::kFlat ? 1 : 0), next,
                            thresholds);
                    } else {
                        const int next_order =
                            match.kind == KeyGlyphKind::kNatural ? natural_order : natural_order;
                        const int next_ord =
                            natural_count + (match.kind == KeyGlyphKind::kNatural ? 1 : 0);
                        next_is_key_or_time = natural_ordinal_ok(next, next_ord, next_order);
                    }
                }
            }
        }
        // CP5-B：紧贴同 y 符头（gap≤0.9deg、head-like 范围）→ 音符临时号，不并入调号；不扩
        // key_box/key_right，不计数；后续内容也不再作为调号候选。
        if (!next_is_key_or_time && !next_is_time &&
            accidental_has_tight_head(gray, cut, lines, item,
                                      static_cast<double>(band.origin_y) +
                                          static_cast<double>(item.run.top + item.run.bottom) / 2.0,
                                      deg, thresholds)) {
            break;
        }
        // CP5-B：标准调号线位/序位（假 key 多为非首位：D#/C#/A#/C♭ 单字形；真调号位偏差≤0.13）。
        bool position_ok = false;
        if (match.kind == KeyGlyphKind::kNatural) {
            position_ok = natural_ordinal_ok(item, natural_count, natural_order);
            if (position_ok && natural_order < 0) {
                natural_order = near_slot(item, key_natural_slot_deg(result.clef, true, 0)) ? 0 : 1;
            }
            if (position_ok) {
                ++natural_count;
            }
        } else if (match.kind == KeyGlyphKind::kSharp) {
            position_ok =
                key_glyph_position_ok(result.clef, lines, deg, band.origin_y, KeyGlyphKind::kSharp,
                                      sharp_count, item, thresholds);
            if (position_ok) {
                ++sharp_count;
            }
        } else {
            position_ok = key_glyph_position_ok(result.clef, lines, deg, band.origin_y,
                                                KeyGlyphKind::kFlat, flat_count, item, thresholds);
            if (position_ok) {
                ++flat_count;
            }
        }
        if (!position_ok) {
            break; // 线位不符：内容临时号/休止等，不是调号（不计候选、不扩 key_box）
        }
        chain.kinds.push_back(match.kind);
        chain.key_right = item.abs_x1;
        union_key_box(item_box(item));
    }
    return chain;
}
// 拍号右缘只来自己识别出的拍号字形框；不再用“header 窗内最右竖向宽墨列”这类像素启发式
// 延伸——该启发式会把紧邻拍号的首音符干当成拍号区域，header_right 随之后移并切掉首音。
int resolve_band_time_right(double deg, const SkeletonThresholds& thresholds, const InkBand& band,
                            const std::vector<HeaderItem>& items, int timesig_index,
                            int staff_middle_y, BandHeader& result) {
    int timesig_right = -1;
    if (timesig_index >= 0) {
        const HeaderItem& item = items[static_cast<std::size_t>(timesig_index)];
        const TimesigGlyph glyph = read_timesig_glyph(band, item, staff_middle_y, deg, thresholds);
        // CP5-B：header 拍号也须过数字模板接受门（与系统内事件同一 change_digit_accept）；
        // 旧实现只看 digits_ok，go_go m43 把首音的音符+符干列 run 读成 1/4（低分）并写事件。
        if (glyph.digits_ok && glyph.confidence >= thresholds.header.change_digit_accept) {
            result.time_box = common::Rect{item.abs_x0, band.origin_y + item.run.top,
                                           item.run.width(), item.run.bottom - item.run.top + 1};
            result.beats = glyph.beats;
            result.beat_type = glyph.beat_type;
            result.time_explicit = true;
            timesig_right = item.abs_x1;
        } else {
            result.warnings.push_back(
                {"time_uncertain", "time signature glyph found but digits unreadable",
                 common::Rect{item.abs_x0, band.origin_y + item.run.top, item.run.width(),
                              item.run.bottom - item.run.top + 1}});
        }
    }
    return timesig_right;
}

void resolve_band_key(const std::vector<KeyGlyphKind>& kinds, const SkeletonThresholds& thresholds,
                      BandHeader& result) {
    // T21：♯/♭/♮ 序列 → fifths（♮ 先取消旧号，再计新号；仅 ♮ 取消到 0 = 已知 C/Am，写 0 并
    // explicit；空序列/混合/超上限 = unknown，不写 0）。关系大小调无法据此区分，不猜 minor，
    // key_major 保持默认 true（已知 limitation）。
    const KeySequenceResult sequence = resolve_key_sequence(kinds, thresholds);
    if (sequence.uncertain) {
        result.warnings.push_back({"key_uncertain",
                                   "mixed or excessive sharp/flat/natural key-signature glyphs",
                                   std::nullopt});
        return;
    }
    if (!sequence.explicit_ok) {
        return;
    }
    result.key_fifths = sequence.fifths;
    result.key_explicit = true;
}

} // namespace aiaomr::skeleton::detail
