#include "../internal/header.hpp"
#include "../internal/image.hpp"
#include "../internal/system_detect.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "meta_internal.hpp"
#include "../system/common.hpp"

namespace aiaomr::skeleton::detail {
namespace {

// 上下半区内可能是多位数（如 12/8）：按列间隙拆成 1–2 个数字再拼成整数。
std::optional<std::pair<int, double>> match_number_in_band(const InkBand& band, int x0, int x1,
                                                           int y0, int y1, double deg,
                                                           const SkeletonThresholds& thresholds) {
    std::vector<std::pair<int, int>> runs;
    int start = -1;
    int last = -1;
    for (int x = x0; x <= x1; ++x) {
        bool ink = false;
        for (int y = y0; y < y1 && y < band.height; ++y) {
            if (band.at_without_line_rows(x, y) != 0) {
                ink = true;
                break;
            }
        }
        if (ink) {
            if (start < 0) {
                start = x;
            }
            last = x;
        } else if (start >= 0 && x - last > 0) {
            runs.emplace_back(start, last);
            start = -1;
        }
    }
    if (start >= 0) {
        runs.emplace_back(start, last);
    }
    if (runs.size() == 1) {
        const int width = x1 - x0 + 1;
        const bool wide = width >= static_cast<int>(std::lround(1.3 * deg));
        if (wide) {
            // 先按单个数字试一次（宽的单个数字可能只是字宽，不是多位数）。
            const auto whole_canvas = digit_canvas(band, x0, x1 + 1, y0, y1);
            if (whole_canvas) {
                const auto whole_digit = match_beat_type_canvas(*whole_canvas, thresholds);
                if (whole_digit.first.has_value()) {
                    return std::make_pair(*whole_digit.first, whole_digit.second);
                }
            }
            // 多位数可能笔画相连、没有完整空白列：取中部墨量最少的列当切点。
            const int margin = std::max(1, width / 5);
            int split_col = -1;
            int best_ink = std::numeric_limits<int>::max();
            for (int x = x0 + margin; x <= x1 - margin; ++x) {
                int ink = 0;
                for (int y = y0; y < y1 && y < band.height; ++y) {
                    ink += band.at_without_line_rows(x, y) != 0 ? 1 : 0;
                }
                if (ink < best_ink) {
                    best_ink = ink;
                    split_col = x;
                }
            }
            if (split_col > x0 && split_col < x1) {
                runs.clear();
                runs.emplace_back(x0, split_col - 1);
                runs.emplace_back(split_col + 1, x1);
            }
        }
    }
    if (runs.empty() || runs.size() > 2) {
        return std::nullopt;
    }
    int value = 0;
    double confidence = 1.0;
    for (const auto& [run_x0, run_x1] : runs) {
        const auto canvas = digit_canvas(band, run_x0, run_x1 + 1, y0, y1);
        if (!canvas) {
            return std::nullopt;
        }
        const auto digit = match_beat_type_canvas(*canvas, thresholds);
        if (!digit.first.has_value()) {
            return std::nullopt;
        }
        value = value * 10 + *digit.first;
        confidence = std::min(confidence, digit.second);
    }
    return std::make_pair(value, confidence);
}

} // namespace

bool is_timesig_geometry(const HeaderItem& item, double deg, const SkeletonThresholds& thresholds,
                         bool allow_wide) {
    const double width_deg = static_cast<double>(item.run.width()) / deg;
    const int top = item.glyph_top >= 0 ? item.glyph_top : item.run.top;
    const int bottom = item.glyph_bottom >= 0 ? item.glyph_bottom : item.run.bottom;
    const double height_deg = static_cast<double>(bottom - top + 1) / deg;
    // allow_wide：多位数拍号（12/8、16/8…）宽出普通单数拍号，中转变更检测放宽上限；
    // header 链仍用严格上限，避免把宽内容字形当成拍号。
    const double max_width = allow_wide ? 3.5 : thresholds.header.timesig_run_max_width_deg;
    const double max_height = allow_wide ? 5.5 : thresholds.header.timesig_max_height_deg;
    return item.split && width_deg >= thresholds.header.timesig_run_min_width_deg &&
           width_deg <= max_width && height_deg >= thresholds.header.timesig_min_height_deg &&
           height_deg <= max_height;
}

TimesigGlyph read_timesig_glyph(const InkBand& band, const HeaderItem& item, int staff_middle_y,
                                double deg, const SkeletonThresholds& thresholds, int split_abs_y) {
    TimesigGlyph glyph;
    const int middle = (split_abs_y >= 0 ? split_abs_y : staff_middle_y) - band.origin_y;
    const int glyph_top = item.glyph_top >= 0 ? item.glyph_top : item.run.top;
    const int glyph_bottom = item.glyph_bottom >= 0 ? item.glyph_bottom : item.run.bottom;
    const int top_y1 = std::min(glyph_bottom + 1, middle);
    const int bottom_y0 = std::max(glyph_top, middle + 1);
    // CP5-B：拍号上下半片各自须是“数字级”宽块。go_go m43 首音（符干+符头列 run）被数字
    // 模板读成 1/4：上半片只有符干（墨宽 ~0.13deg）；真 4/4/2/4 数字半片约 0.8–1.1deg。
    const auto half_width_ok = [&](int ya, int yb) {
        int min_x = item.run.x1 + 1;
        int max_x = item.run.x0 - 1;
        for (int row = std::max(0, ya); row < std::min(yb, band.height); ++row) {
            for (int col = item.run.x0; col <= item.run.x1; ++col) {
                if (band.at_without_line_rows(col, row) != 0) {
                    min_x = std::min(min_x, col);
                    max_x = std::max(max_x, col);
                }
            }
        }
        if (max_x < min_x) {
            return false;
        }
        return static_cast<double>(max_x - min_x + 1) / deg >=
               thresholds.header.timesig_half_min_width_deg;
    };
    if (!half_width_ok(glyph_top, top_y1) || !half_width_ok(bottom_y0, glyph_bottom + 1)) {
        return glyph;
    }
    const auto top_digit =
        match_number_in_band(band, item.run.x0, item.run.x1, glyph_top, top_y1, deg, thresholds);
    const auto bottom_digit = match_number_in_band(band, item.run.x0, item.run.x1, bottom_y0,
                                                   glyph_bottom + 1, deg, thresholds);
    if (top_digit.has_value() && bottom_digit.has_value()) {
        glyph.digits_ok = true;
        glyph.beats = top_digit->first;
        glyph.beat_type = bottom_digit->first;
        glyph.confidence = std::min(top_digit->second, bottom_digit->second);
        // 合理性闸：拍号分母只可能是 2/4/8/16/32，分子 1–32；否则是噪声字形误配。
        const bool denominator_ok = glyph.beat_type == 2 || glyph.beat_type == 4 ||
                                    glyph.beat_type == 8 || glyph.beat_type == 16 ||
                                    glyph.beat_type == 32;
        if (!denominator_ok || glyph.beats < 1 || glyph.beats > 32) {
            glyph.digits_ok = false;
            glyph.beats = 0;
            glyph.beat_type = 0;
            glyph.confidence = 0.0;
        }
    }
    return glyph;
}

// 系统内拍号变更检测：每个 staff 行，在每个小节起点窗口找“split 字形 + 上下数字都过阈值”；
// 另在系统末窗口找 courtesy 拍号（换行提示，不改本系统）。只产出事件，不改 meta.time_signatures。
std::vector<TimeSigEvent> detect_time_signature_events(const Gray& gray, const SystemCore& system,
                                                       const std::vector<common::Rect>& boxes,
                                                       int first_measure, double cut,
                                                       const SkeletonThresholds& thresholds,
                                                       std::vector<SkeletonWarning>* warnings,
                                                       const SystemHeader* header) {
    std::vector<TimeSigEvent> events;
    if (gray.empty() || boxes.empty() || system.deg <= 0.0f) {
        return events;
    }
    const double deg = system.deg;
    struct RowRef {
        int row_index{0};
        const std::vector<float>* lines{nullptr};
    };
    std::vector<RowRef> rows;
    for (std::size_t index = 0; index < system.rows.size(); ++index) {
        const SystemRow& row = system.rows[index];
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            rows.push_back(RowRef{static_cast<int>(index), &row.lines});
        }
    }
    if (rows.empty()) {
        rows.push_back(RowRef{0, &system.staff_lines});
    }
    // 系统首格的拍号通常由 header 负责；只有 header 没读出来的行才补扫首格。
    const auto header_time_known = [header](int row_index) {
        if (header == nullptr) {
            return false;
        }
        for (const RowHeader& row_header : header->rows) {
            if (row_header.row_index == row_index) {
                return row_header.time_explicit;
            }
        }
        return false;
    };
    const auto scan_window = [&](int measure, int x0, int x1, TimeSigSource source,
                                 bool first_box) {
        if (x1 <= x0) {
            return;
        }
        for (const RowRef& row : rows) {
            if (first_box && header_time_known(row.row_index)) {
                continue;
            }
            const std::vector<float>& lines = *row.lines;
            if (lines.size() < 2) {
                continue;
            }
            // 系统内拍号（m108 2/4）可高出顶线 1.09deg；用拍号事件专用余量（1.25/1.0deg），
            // 否则 band 切掉数字顶部导致 geometry/读数失败（header 的 .7 余量不适用于事件）。
            const int y0 = static_cast<int>(
                std::lround(lines.front() - thresholds.header.timesig_event_top_pad_deg * deg));
            const int y1 =
                static_cast<int>(std::lround(
                    lines.back() + thresholds.header.timesig_event_bottom_pad_deg * deg)) +
                1;
            const InkBand band = ink_band(gray, cut, x0, y0, x1, y1, lines);
            if (band.empty()) {
                continue;
            }
            const int middle =
                lines.size() >= 3
                    ? static_cast<int>(std::lround(lines[lines.size() / 2]))
                    : static_cast<int>(std::lround((lines.front() + lines.back()) / 2.0));
            const std::vector<HeaderItem> items = header_items(band, middle);
            const std::size_t before_row = events.size();
            for (const HeaderItem& item : items) {
                if (!is_timesig_geometry(item, deg, thresholds, true)) {
                    continue;
                }
                const TimesigGlyph glyph = read_timesig_glyph(band, item, middle, deg, thresholds);
                TimeSigEvent event;
                event.measure = measure;
                event.row_index = row.row_index;
                event.box = common::Rect{item.abs_x0, band.origin_y + item.run.top,
                                         item.run.width(), item.run.bottom - item.run.top + 1};
                event.beats = glyph.beats;
                event.beat_type = glyph.beat_type;
                event.source = source;
                if (!glyph.digits_ok) {
                    continue; // 判不准只丢事件（evidence 通道后续再加），不硬判
                }
                if (glyph.confidence < thresholds.header.change_digit_accept) {
                    continue; // 模板分过低：多为噪声字形误配，宁缺勿滥
                }
                event.confidence = glyph.confidence;
                events.push_back(event);
                break; // 每个窗口/行只取第一个拍号字形
            }
            if (events.size() != before_row) {
                continue;
            }
            // 跨小节 slur/连线会把 barline、拍号列连成一个宽列 run，使上面的
            // header_items 几何门失败；且拍号数字（2/4）的上下分割不一定在谱表中线。
            // 后备：按列竖向墨程挑出高数字列，取窄子带（剥掉横向连线），在子带内
            // 枚举数字间分割行读数；无新阈值，复用 timesig_min_height / 最大宽。
            const int min_span_rows = std::max(
                1, static_cast<int>(std::lround(thresholds.header.timesig_min_height_deg * deg)));
            std::vector<int> column_top(static_cast<std::size_t>(band.width), band.height);
            std::vector<int> column_bottom(static_cast<std::size_t>(band.width), -1);
            for (int col = 0; col < band.width; ++col) {
                for (int row = 0; row < band.height; ++row) {
                    if (band.at_without_line_rows(col, row) == 0) {
                        continue;
                    }
                    column_top[static_cast<std::size_t>(col)] =
                        std::min(column_top[static_cast<std::size_t>(col)], row);
                    column_bottom[static_cast<std::size_t>(col)] =
                        std::max(column_bottom[static_cast<std::size_t>(col)], row);
                }
            }
            const double min_width = thresholds.header.timesig_run_min_width_deg * deg;
            const double max_width = 3.5 * deg; // allow_wide：与 is_timesig_geometry 一致
            for (int start = 0; start < band.width;) {
                const auto span_at = [&](int col) {
                    const int bottom = column_bottom[static_cast<std::size_t>(col)];
                    const int top = column_top[static_cast<std::size_t>(col)];
                    return bottom < top ? 0 : bottom - top + 1;
                };
                if (span_at(start) < min_span_rows) {
                    ++start;
                    continue;
                }
                int end = start;
                int top = band.height;
                int bottom = -1;
                while (end < band.width && span_at(end) >= min_span_rows) {
                    top = std::min(top, column_top[static_cast<std::size_t>(end)]);
                    bottom = std::max(bottom, column_bottom[static_cast<std::size_t>(end)]);
                    ++end;
                }
                const int run_width = end - start;
                if (run_width < min_width || run_width > max_width) {
                    start = end;
                    continue;
                }
                const double height_deg = static_cast<double>(bottom - top + 1) / deg;
                if (height_deg < thresholds.header.timesig_min_height_deg || height_deg > 5.5) {
                    start = end;
                    continue;
                }
                // 窄子带：只拷这些高数字列，横向糊过来的连线列不进子带。
                InkBand clean;
                clean.origin_x = band.origin_x + start;
                clean.origin_y = band.origin_y;
                clean.width = run_width;
                clean.height = band.height;
                clean.bits.resize(static_cast<std::size_t>(clean.width) *
                                  static_cast<std::size_t>(clean.height));
                for (int row = 0; row < band.height; ++row) {
                    for (int col = 0; col < run_width; ++col) {
                        clean.bits[static_cast<std::size_t>(row) *
                                       static_cast<std::size_t>(clean.width) +
                                   static_cast<std::size_t>(col)] =
                            band.at_without_line_rows(start + col, row);
                    }
                }
                HeaderItem item;
                item.run = ColumnRun{0, run_width - 1, top, bottom};
                item.abs_x0 = clean.origin_x;
                item.abs_x1 = clean.origin_x + run_width - 1;
                for (int row = top; row <= bottom; ++row) {
                    for (int col = 0; col < run_width; ++col) {
                        if (clean.at(col, row) != 0) {
                            if (item.glyph_top < 0) {
                                item.glyph_top = row;
                            }
                            item.glyph_bottom = row;
                        }
                    }
                }
                bool above = false;
                bool below = false;
                for (int row = top; row <= bottom; ++row) {
                    bool any = false;
                    for (int col = 0; col < run_width; ++col) {
                        if (clean.at(col, row) != 0) {
                            any = true;
                            break;
                        }
                    }
                    if (!any) {
                        continue;
                    }
                    const int abs_y = clean.origin_y + row;
                    above = above || abs_y < middle;
                    below = below || abs_y > middle;
                }
                item.split = above && below;
                TimesigGlyph best;
                int best_split = -1;
                if (item.split) {
                    for (int split = top + 1; split <= bottom; ++split) {
                        const TimesigGlyph glyph = read_timesig_glyph(
                            clean, item, middle, deg, thresholds, clean.origin_y + split);
                        if (!glyph.digits_ok ||
                            glyph.confidence < thresholds.header.change_digit_accept ||
                            glyph.confidence <= best.confidence) {
                            continue;
                        }
                        best = glyph;
                        best_split = split;
                    }
                }
                if (best_split >= 0) {
                    TimeSigEvent event;
                    event.measure = measure;
                    event.row_index = row.row_index;
                    event.box = common::Rect{clean.origin_x, clean.origin_y + top, run_width,
                                             bottom - top + 1};
                    event.beats = best.beats;
                    event.beat_type = best.beat_type;
                    event.source = source;
                    event.confidence = best.confidence;
                    events.push_back(event);
                    break;
                }
                start = end;
            }
        }
    };

    const int window_px = static_cast<int>(std::lround(4.0 * deg));
    const int wide_window_px = static_cast<int>(std::lround(6.0 * deg));
    // 每格起点都扫：系统首格只在 header 没读出行时补扫（上面 header_time_known 过滤）。
    for (std::size_t box_index = 0; box_index < boxes.size(); ++box_index) {
        const common::Rect& box = boxes[box_index];
        const int limit = std::min(wide_window_px, std::max(window_px, box.width / 3));
        int x0 = std::max(box.x, 0);
        int x1 = std::min(box.x1() - 1, box.x + limit);
        if (box_index == 0) {
            // 系统起点的拍号可能已随 header 一起被裁掉（在首格左缘之外），向左补扫；
            // 只有 header 没读出行时才会真正使用这个窗口。
            x0 = std::max(0, box.x - wide_window_px);
            x1 = std::min(box.x1() - 1, box.x + window_px);
        }
        scan_window(first_measure + static_cast<int>(box_index), x0, x1, TimeSigSource::kChange,
                    box_index == 0);
    }
    // 系统末 courtesy：最后一个 box 的右端窗口；measure 记“下一系统首小节”的占位值。
    if (boxes.size() >= 2) {
        const common::Rect& last = boxes.back();
        const int x0 = std::max(last.x, last.x1() - window_px);
        const int x1 = std::max(x0 + 1, last.x1() - 1);
        scan_window(first_measure + static_cast<int>(boxes.size()), x0, x1,
                    TimeSigSource::kCourtesy, false);
    }

    // 去重：同 measure/source 下，行间重复值只留 x 最小者；不同值都保留并记 warning。
    std::map<std::pair<int, int>, std::vector<TimeSigEvent>> grouped;
    for (const TimeSigEvent& event : events) {
        grouped[{event.measure, static_cast<int>(event.source)}].push_back(event);
    }
    std::vector<TimeSigEvent> deduped;
    for (auto& [key, group] : grouped) {
        (void)key;
        std::vector<std::pair<int, int>> values;
        for (const TimeSigEvent& event : group) {
            if (event.beats > 0 && event.beat_type > 0) {
                const std::pair<int, int> value{event.beats, event.beat_type};
                bool seen = false;
                for (const auto& existing : values) {
                    if (existing == value) {
                        seen = true;
                        break;
                    }
                }
                if (!seen) {
                    values.push_back(value);
                }
            }
        }
        if (values.size() > 1 && warnings != nullptr) {
            warnings->push_back({"time_signature_row_conflict",
                                 "staff rows disagree on time signature at the same measure",
                                 std::nullopt});
        }
        std::vector<TimeSigEvent> kept;
        for (const TimeSigEvent& event : group) {
            bool duplicate = false;
            for (const TimeSigEvent& kept_event : kept) {
                if (kept_event.beats == event.beats && kept_event.beat_type == event.beat_type &&
                    std::abs(kept_event.box.x - event.box.x) <=
                        static_cast<int>(std::lround(0.4 * deg))) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) {
                kept.push_back(event);
            }
        }
        deduped.insert(deduped.end(), kept.begin(), kept.end());
    }
    std::sort(deduped.begin(), deduped.end(),
              [](const TimeSigEvent& left, const TimeSigEvent& right) {
                  if (left.measure != right.measure) {
                      return left.measure < right.measure;
                  }
                  return left.box.x < right.box.x;
              });
    return deduped;
}

} // namespace aiaomr::skeleton::detail
