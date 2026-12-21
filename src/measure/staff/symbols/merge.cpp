#include "internal.hpp"

#include <utility>
#include <vector>

#include "../../internal/row_frame.hpp"
#include "../../internal.hpp"
#include "staff_symbols_extra.hpp"

namespace aiaomr::measure::detail::staff {

common::Result<StaffSymbols> merge_staff_rows(const skeleton::MeasureInput& crop,
                                              const StaffSymbolOptions& options) {
    std::vector<const skeleton::MeasureRow*> staff_rows;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (is_symbol_staff_row(row)) {
            staff_rows.push_back(&row);
        }
    }
    StaffSymbols merged;
    merged.index = crop.index;
    for (const skeleton::MeasureRow* row : staff_rows) {
        skeleton::MeasureInput sub;
        sub.index = crop.index;
        sub.deg = crop.deg;
        // 行裁片可能缺席（keep_crop_sub_images=false）：按 local_box 从整格现裁。
        common::Image row_scratch;
        sub.image = row_input(crop, *row, row_scratch);
        sub.staff_lines = row->lines;
        const int dx_row = row->local_box.x;
        const int dy_row = row->local_box.y;
        for (const common::Rect& exclusion : crop.glyph_exclusions) {
            sub.glyph_exclusions.push_back(common::Rect{exclusion.x - dx_row, exclusion.y - dy_row,
                                                        exclusion.width, exclusion.height});
        }
        auto read = read_staff_symbols(sub, options);
        if (!read) {
            return read.error();
        }
        const StaffSymbols& part = read.value();
        const float dx = static_cast<float>(row->local_box.x);
        const float dy = static_cast<float>(row->local_box.y);
        const int head_base = static_cast<int>(merged.noteheads.size());
        const int stem_base = static_cast<int>(merged.stems.size());
        for (NoteHead head : part.noteheads) {
            head.box.x += static_cast<int>(dx);
            head.box.y += static_cast<int>(dy);
            head.cx += dx;
            head.cy += dy;
            merged.noteheads.push_back(head);
        }
        for (Stem stem : part.stems) {
            stem.box.x += static_cast<int>(dx);
            stem.box.y += static_cast<int>(dy);
            stem.x += dx;
            stem.y_top += dy;
            stem.y_bottom += dy;
            merged.stems.push_back(stem);
        }
        for (BeamMark beam : part.beams) {
            for (common::PointF& point : beam.quad) {
                point.x += dx;
                point.y += dy;
            }
            for (int& stem_index : beam.stems) {
                stem_index += stem_base;
            }
            merged.beams.push_back(std::move(beam));
        }
        for (FlagMark flag : part.flags) {
            for (common::PointF& point : flag.centerline) {
                point.x += dx;
                point.y += dy;
            }
            for (common::PointF& point : flag.ink) {
                point.x += dx;
                point.y += dy;
            }
            flag.box.x += static_cast<int>(dx);
            flag.box.y += static_cast<int>(dy);
            flag.stem_index += stem_base;
            merged.flags.push_back(std::move(flag));
        }
        for (ConnectorMark connector : part.connectors) {
            connector.box.x += static_cast<int>(dx);
            connector.box.y += static_cast<int>(dy);
            for (common::PointF& point : connector.points) {
                point.x += dx;
                point.y += dy;
            }
            if (connector.from_head >= 0) {
                connector.from_head += head_base;
            }
            if (connector.to_head >= 0) {
                connector.to_head += head_base;
            }
            merged.connectors.push_back(std::move(connector));
        }
        // 滑音斜线同属 staff 符号：合并时平移框/折线并重绑符头下标（此前遗漏，多行会丢）。
        for (StaffSlide slide : part.slides) {
            slide.box.x += static_cast<int>(dx);
            slide.box.y += static_cast<int>(dy);
            for (common::PointF& point : slide.points) {
                point.x += dx;
                point.y += dy;
            }
            if (slide.from_head >= 0) {
                slide.from_head += head_base;
            }
            if (slide.to_head >= 0) {
                slide.to_head += head_base;
            }
            merged.slides.push_back(std::move(slide));
        }
        // 融合后的 legato/shift pair 同属 staff 符号：平移 slide/arc 几何并重绑 head 下标。
        for (StaffSlidePair pair : part.slide_pairs) {
            pair.slide_box.x += static_cast<int>(dx);
            pair.slide_box.y += static_cast<int>(dy);
            for (common::PointF& point : pair.slide_points) {
                point.x += dx;
                point.y += dy;
            }
            if (pair.arc_box.has_value()) {
                pair.arc_box->x += static_cast<int>(dx);
                pair.arc_box->y += static_cast<int>(dy);
            }
            for (common::PointF& point : pair.arc_points) {
                point.x += dx;
                point.y += dy;
            }
            if (pair.from_head >= 0) {
                pair.from_head += head_base;
            }
            if (pair.to_head >= 0) {
                pair.to_head += head_base;
            }
            merged.slide_pairs.push_back(std::move(pair));
        }
        append_shifted_extras(merged, part, static_cast<int>(dx), static_cast<int>(dy));
        // B6：多行系统的 head trace 随行裁片平移合并（只观测；框与单行路径同帧）。
        for (DecisionTrace trace : part.decision_trace) {
            if (trace.box.has_value()) {
                trace.box->x += static_cast<int>(dx);
                trace.box->y += static_cast<int>(dy);
            }
            merged.decision_trace.push_back(std::move(trace));
        }
        merged.timings += part.timings;
        merged.counts.thresholded += part.counts.thresholded;
        merged.counts.local_max += part.counts.local_max;
        merged.counts.verified += part.counts.verified;
        merged.counts.hollow_checked += part.counts.hollow_checked;
        merged.warnings.insert(merged.warnings.end(), part.warnings.begin(), part.warnings.end());
    }
    return merged;
}

} // namespace aiaomr::measure::detail::staff
