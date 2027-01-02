#include "../internal/header.hpp"
#include "../internal/image.hpp"
#include "../internal/system_detect.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "meta_internal.hpp"
#include "../system/common.hpp"

namespace aiaomr::skeleton::detail {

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
            const std::vector<HeaderItem> items =
                header_items(band, middle, deg, -1, /*refine=*/false);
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
                if (item.split) {
                    const std::optional<TimesigGlyph> read =
                        read_stacked_timesig(clean, item, deg, thresholds);
                    if (read.has_value()) {
                        TimeSigEvent event;
                        event.measure = measure;
                        event.row_index = row.row_index;
                        event.box = common::Rect{clean.origin_x, clean.origin_y + top, run_width,
                                                 bottom - top + 1};
                        event.beats = read->beats;
                        event.beat_type = read->beat_type;
                        event.source = source;
                        event.confidence = read->confidence;
                        events.push_back(event);
                        break;
                    }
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
