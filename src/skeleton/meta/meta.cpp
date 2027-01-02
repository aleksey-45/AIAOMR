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

// 谱号右侧 header 字形链：调号字形类别（已过模板门）、调号右缘与拍号项下标。
struct BandKeyChain {
    std::vector<KeyGlyphKind> kinds;
    int key_right{-1};
    int timesig_index{-1};
    // CP5-B：key 区出现无法判定的候选（模板未过但似竖笔 / 宽 key 簇分解失败）→ 不适用
    // 「无 key 候选即已知 C」；被位置/紧贴门剔除的临时号/休止等正文不算候选。
    bool uncertain_candidate{false};
};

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
        for (int index = 0; index < cluster->count; ++index) {
            chain.kinds.push_back(KeyGlyphKind::kSharp);
        }
        sharp_count += cluster->count;
        chain.key_right = item.abs_x1;
        union_key_box(cluster->box);
        return true;
    };
    const auto append_flat_cluster = [&](const HeaderItem& item, int first_ordinal) {
        const auto cluster =
            decompose_flat_cluster(band, lines, item, result.clef, deg, thresholds, first_ordinal);
        if (!cluster.has_value()) {
            return false;
        }
        for (int index = 0; index < cluster->count; ++index) {
            chain.kinds.push_back(KeyGlyphKind::kFlat);
        }
        flat_count += cluster->count;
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
            // 已确认若干 ♭ 后，后续宽块若分解成标准 ♭ 槽位/间距则仍是调号续接；
            // 此时不能先按拍号几何截断（首系统 4–5 枚 ♭ 的宽块可落进拍号几何带）。
            if (flat_count > 0 && sharp_count == 0 && natural_count == 0 &&
                append_flat_cluster(item, flat_count)) {
                continue;
            }
            // 3) 读不出的拍号候选（几何像拍号）→ 按拍号结束链（旧行为：time_uncertain）。
            if (is_timesig_geometry(item, deg, thresholds)) {
                chain.timesig_index = static_cast<int>(index);
                break;
            }
            // 多枚 ♭ 紧邻也会粘成宽块（5♭ 簇高约 4.4deg，不能按单字形高度带截断）；
            // 先排除拍号几何，再按标准 ♭ 槽位/间距分解，避免把上下叠的拍号数字误当 ♭ 簇。
            if (sharp_count == 0 && natural_count == 0 && append_flat_cluster(item, flat_count)) {
                continue;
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
            } else if ((result.clef != Clef::kTreble || !single_key_geometry(next)) &&
                       is_timesig_geometry(next, deg, thresholds)) {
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
        const bool tight_head =
            !next_is_key_or_time && !next_is_time &&
            accidental_has_tight_head(gray, cut, lines, item,
                                      static_cast<double>(band.origin_y) +
                                          static_cast<double>(item.run.top + item.run.bottom) / 2.0,
                                      deg, thresholds);
        if (tight_head) {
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

// 检测一条 staff 行：谱号 → 调号（只在该行谱带内）→ 拍号（单独搜索）。
BandHeader detect_band_header(const Gray& gray, double cut, const std::vector<float>& lines,
                              double deg, const SkeletonThresholds& thresholds, int x_left) {
    BandHeader result;
    const double staff_top = lines.front();
    const double staff_bottom = lines.back();
    const int staff_middle_y =
        lines.size() >= 3 ? static_cast<int>(std::lround(lines[lines.size() / 2]))
                          : static_cast<int>(std::lround((staff_top + staff_bottom) / 2.0));
    const int y0 = static_cast<int>(std::lround(staff_top - thresholds.header.band_pad_deg * deg));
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
    InkBand band = ink_band(gray, cut, x_left, y0, item_x1, y1, lines);
    if (band.empty()) {
        result.warnings.push_back(
            {"header_invalid", "header band is empty after clipping", std::nullopt});
        return result;
    }
    std::vector<HeaderItem> items = header_items(band, staff_middle_y, deg, -1, false);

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
    // header 带先只用 band_pad_deg 建（不改 bass/V 的常规行为）；高音谱表里紧邻谱号的调号
    // 字形（G♯ 槽位）可能高出顶线 ~1.8deg，被 base band 顶截断。不再写死 treble pad：对
    // 谱号后、拍号前的 key 形状列段（单字形或宽簇），若顶到了 band 上缘，沿其实际列范围
    // 向上扫描页面墨迹（连续暗行直到空白）得到真实 bbox 顶，取最小顶重建 band。谱表上方
    // 印刷的小节号/tempo 字样不与谱表带相交，不会被谱号右侧这段扫描吸进来。
    if (result.clef != Clef::kUnknown && effective_clef_index >= 0) {
        const int base_top = band.origin_y;
        int extended_top = base_top;
        // 先在 base band 上按“谱号右侧严格列连通”重建 items：高音 G♯ 与拍号之间的抗锯齿
        // halo 单行会把两者粘成一块，补带循环就看不到被 band 上缘截断的 G♯ 列段
        // （实测 sys6 treble 只剩 2#）。严格口径与 band 重建后一致。
        if (result.clef == Clef::kTreble) {
            int strict_from = -1;
            if (static_cast<std::size_t>(effective_clef_index) < items.size()) {
                strict_from = items[static_cast<std::size_t>(effective_clef_index)].abs_x1 + 1 -
                              band.origin_x;
            }
            items = header_items(band, staff_middle_y, deg, strict_from > 0 ? strict_from : -1,
                                 /*refine=*/true);
        }
        // 只有 key 字形的列范围需要把 band 顶抬到 base band 之上；重建后把这些列之外的
        // 高位墨迹清掉，避免谱表上方的 tempo 字样与拍号/音符列粘连成一块（实测 tempo 与
        // 4/4 合并会把拍号高度撑到 5.8deg，超过拍号高度带）。
        std::vector<std::pair<int, int>> raised_ranges;
        // 上采样/抗锯齿会让细升号竖笔出现浅缝：补扫允许约 0.1deg 的空白行（相对量，
        // 不是绝对 px 判定），逐行一断就停会把字形截短。
        const bool treble_header = result.clef == Clef::kTreble;
        const int raise_gap_rows =
            treble_header ? std::max(1, static_cast<int>(std::lround(0.1 * deg))) : 0;
        bool key_probed = false;
        for (std::size_t probe = static_cast<std::size_t>(effective_clef_index) + 1;
             probe < items.size(); ++probe) {
            const HeaderItem& item = items[probe];
            const double width_deg = static_cast<double>(item.run.width()) / deg;
            const double height_deg = static_cast<double>(item.run.bottom - item.run.top + 1) / deg;
            const bool clipped_top = item.run.top == 0;
            if (height_deg < thresholds.header.key_min_height_deg &&
                !(treble_header && clipped_top && key_probed)) {
                continue; // 跳过谱号圆点/小碎片（已见 key 后，顶到 band 上缘的 G♯ 残片要补扫）
            }
            if (header_timesig_readable(band, item, lines, deg, thresholds)) {
                break; // 拍号已到，key 区结束
            }
            const bool single_key = width_deg >= thresholds.header.key_run_min_width_deg &&
                                    width_deg <= thresholds.header.key_run_max_width_deg &&
                                    height_deg > thresholds.header.key_min_height_deg &&
                                    height_deg <= thresholds.header.key_max_height_deg;
            const bool cluster_key = width_deg >= thresholds.header.key_cluster_min_width_deg &&
                                     height_deg >= thresholds.header.key_min_height_deg;
            const bool clipped_key_fragment =
                treble_header && clipped_top && key_probed &&
                width_deg >= thresholds.header.key_run_min_width_deg &&
                width_deg <= thresholds.header.key_run_max_width_deg;
            if (!single_key && !cluster_key && !clipped_key_fragment) {
                break; // 非 key/拍号形状（如首音）→ key 区结束，不扩 band
            }
            key_probed = key_probed || single_key || cluster_key;
            if (item.run.top != 0) {
                continue; // 该字形已完整；续接的 key 列段可能还顶到 band 上缘
            }
            const int x0 = std::clamp(item.abs_x0, 0, gray.width);
            const int x1 = std::clamp(item.abs_x1 + 1, 0, gray.width);
            int top_y = band.origin_y;
            int blank_rows = 0;
            for (int y = band.origin_y - 1; y >= 0; --y) {
                bool ink = false;
                for (int x = x0; x < x1; ++x) {
                    if (static_cast<double>(gray.at(x, y)) < cut) {
                        ink = true;
                        break;
                    }
                }
                if (!ink) {
                    if (++blank_rows > raise_gap_rows) {
                        break;
                    }
                    continue;
                }
                blank_rows = 0;
                top_y = y;
            }
            extended_top = std::min(extended_top, top_y);
            raised_ranges.emplace_back(item.abs_x0, item.abs_x1);
        }
        if (extended_top < base_top) {
            InkBand expanded = ink_band(gray, cut, x_left, extended_top, item_x1, y1, lines);
            if (!expanded.empty()) {
                const int raised_rows = std::min(base_top - expanded.origin_y, expanded.height);
                for (int col = 0; col < expanded.width; ++col) {
                    const int page_x = expanded.origin_x + col;
                    bool key_column = false;
                    for (const auto& [range_x0, range_x1] : raised_ranges) {
                        if (page_x >= range_x0 && page_x <= range_x1) {
                            key_column = true;
                            break;
                        }
                    }
                    // 非 key 列只有在高位墨迹与 base band 顶（紧邻 base_top 的上一行）连续时
                    // 才保留（高音符干/加线）；与 base band 断开的独立高位字样（tempo/小节号）
                    // 清掉，避免它们与拍号/音符列并成同一列段。
                    const bool attaches = raised_rows > 0 && expanded.at(col, raised_rows - 1) != 0;
                    if (key_column || attaches) {
                        continue;
                    }
                    for (int row = 0; row < raised_rows; ++row) {
                        expanded.bits[static_cast<std::size_t>(row) * expanded.width +
                                      static_cast<std::size_t>(col)] = 0;
                    }
                }
                band = std::move(expanded);
                items = header_items(band, staff_middle_y, deg, -1,
                                     /*refine=*/result.clef == Clef::kTreble);
                const int relocated = clef_item_index_for_box(items, result.clef_box);
                if (relocated >= 0) {
                    effective_clef_index = relocated;
                }
            }
        }
    }

    // 谱号之前的列（谱号/其左侧）保持旧的宽松列连通；谱号右侧（调号/拍号/内容）用严格
    // 列连通：只有「单行且紧邻谱线」的墨才当抗锯齿 halo 忽略，避免一行浅灰横跨把
    // key+拍号粘成宽块；多行字形笔画与非贴线的单行连接列都保留（不拆裂谱号/升号）。
    if (result.clef == Clef::kTreble && effective_clef_index >= 0 &&
        static_cast<std::size_t>(effective_clef_index) < items.size()) {
        const int strict_from =
            items[static_cast<std::size_t>(effective_clef_index)].abs_x1 + 1 - band.origin_x;
        if (strict_from > 0) {
            items = header_items(band, staff_middle_y, deg, strict_from);
        }
    }

    // 2) header 字形链：谱号右侧连续字形；遇到大间隙/小节线形/内容字形就停。
    //    调号、拍号都在这个链内，但各自独立识别（拍号不依赖调号是否成功）。gap 超界时
    //    调号簇以“竖笔成对 + 标准 ♯ 槽位可分解”、拍号以“数字模板可读”作为结构例外。
    const int clef_chain_right =
        override_chain_start && !result.clef_box.empty() ? result.clef_box.x1() : 0;
    const int chain_end = header_chain_end(items, band, effective_clef_index, clef_chain_right,
                                           lines, result.clef, deg, thresholds);
    const BandKeyChain chain = scan_band_key_chain(gray, cut, band, items, effective_clef_index,
                                                   chain_end, lines, deg, thresholds, result);

    // 3) 拍号：链内第一个“上下 split 的宽字形”；数字模板识别拍数/拍值。
    const int timesig_right = resolve_band_time_right(deg, thresholds, band, items,
                                                      chain.timesig_index, staff_middle_y, result);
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
                              timesig_right, fallback_right, result);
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
        const BandHeader band_header =
            detect_band_header(gray, cut, *header_lines, row_deg, thresholds, x_left);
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
