#include "review_page.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::cli {
namespace {

namespace fs = std::filesystem;

std::string label_for_rest(const measure::StaffRest& rest) {
    const char* name = "?";
    switch (rest.kind) {
        case measure::RestKind::kWhole: name = "whole"; break;
        case measure::RestKind::kHalf: name = "half"; break;
        case measure::RestKind::kQuarter: name = "quarter"; break;
        case measure::RestKind::kEighth: name = "8th"; break;
        case measure::RestKind::kSixteenth: name = "16th"; break;
        case measure::RestKind::kThirtySecond: name = "32nd"; break;
        case measure::RestKind::kSixtyFourth: name = "64th"; break;
        case measure::RestKind::kUnknown: name = "?"; break;
    }
    std::string label = "rest " + std::string(name) + " @L";
    label += rest.line_index >= 0 ? std::to_string(rest.line_index) : "?";
    if (rest.full_bar) {
        label += " full";
    }
    return label;
}

common::Rect offset_rect(const common::Rect& box, const common::Rect& frame) {
    return common::Rect{box.x + frame.x, box.y + frame.y, box.width, box.height};
}

common::Rect head_review_box(const measure::NoteHead& head, int dx, int dy) {
    return offset_rect(head.box, common::Rect{dx, dy, 0, 0});
}

// 多 staff 行（如钢琴双谱表）的符号在 measure 层已换算回整格裁片坐标。
int count_staff_rows(const skeleton::MeasureCrop& crop) {
    int count = 0;
    for (const skeleton::MeasureRow& row : crop.rows) {
        if (row.kind == skeleton::RowKind::kStaff && !row.image.empty() &&
            row.lines.size() >= 2) {
            ++count;
        }
    }
    return count;
}

common::ReviewItem head_review_item(const measure::NoteHead& head, double deg, int dx,
                                    int dy) {
    common::ReviewItem item;
    item.kind = "staff_ellipse";
    item.color = "#FF00FF";
    item.label = "";
    item.bbox = head_review_box(head, dx, dy);
    if (deg > 0.0 && head.ellipse_width_deg > 0.0f && head.ellipse_height_deg > 0.0f) {
        // 直接画匹配模板的椭圆（全轴长），不再用 head.box 反解；box 只用于定位/标注。
        item.ellipse_axes = common::PointF{
            static_cast<float>(head.ellipse_width_deg * deg),
            static_cast<float>(head.ellipse_height_deg * deg)};
        item.angle_deg = head.ellipse_angle_deg;
    } else {
        item.ellipse_axes = common::PointF{static_cast<float>(head.box.width),
                                           static_cast<float>(head.box.height)};
        item.angle_deg = head.angle_deg;
    }
    return item;
}

const char* flag_color(int hook_index) {
    static constexpr const char* kColors[] = {"#F48FB1", "#E91E63", "#AB47BC"};
    const int index = std::clamp(hook_index - 1, 0, 2);
    return kColors[index];
}

common::ReviewItem flag_review_item(const measure::FlagMark& flag, int dx, int dy) {
    common::ReviewItem item;
    item.kind = "flag";
    item.color = flag_color(flag.hook_index);
    item.polyline = flag.centerline;
    item.points = flag.ink;
    float min_x = static_cast<float>(flag.box.x);
    float max_x = static_cast<float>(flag.box.x + flag.box.width);
    float min_y = static_cast<float>(flag.box.y);
    float max_y = static_cast<float>(flag.box.y + flag.box.height);
    for (common::PointF& point : *item.polyline) {
        point.x += static_cast<float>(dx);
        point.y += static_cast<float>(dy);
    }
    if (item.points.has_value()) {
        for (common::PointF& point : *item.points) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
        if (!item.points->empty()) {
            min_x = item.points->front().x;
            max_x = min_x;
            min_y = item.points->front().y;
            max_y = min_y;
            for (const common::PointF& point : *item.points) {
                min_x = std::min(min_x, point.x);
                max_x = std::max(max_x, point.x);
                min_y = std::min(min_y, point.y);
                max_y = std::max(max_y, point.y);
            }
        }
    }
    item.bbox = common::Rect{static_cast<int>(std::lround(min_x)),
                             static_cast<int>(std::lround(min_y)),
                             std::max(1, static_cast<int>(std::lround(max_x - min_x))),
                             std::max(1, static_cast<int>(std::lround(max_y - min_y)))};
    return item;
}

common::ReviewItem beam_review_item(const measure::BeamMark& beam, int dx, int dy) {    common::ReviewItem item;
    item.kind = "beam";
    item.color = "#C77DFF";
    item.quad = beam.quad;
    float min_x = beam.quad[0].x;
    float max_x = beam.quad[0].x;
    float min_y = beam.quad[0].y;
    float max_y = beam.quad[0].y;
    for (common::PointF& point : *item.quad) {
        point.x += static_cast<float>(dx);
        point.y += static_cast<float>(dy);
        min_x = std::min(min_x, point.x);
        max_x = std::max(max_x, point.x);
        min_y = std::min(min_y, point.y);
        max_y = std::max(max_y, point.y);
    }
    item.bbox = common::Rect{static_cast<int>(std::lround(min_x)),
                             static_cast<int>(std::lround(min_y)),
                             std::max(1, static_cast<int>(std::lround(max_x - min_x))),
                             std::max(1, static_cast<int>(std::lround(max_y - min_y)))};
    return item;
}

common::Rect padded_rect(const common::Rect& box, const common::Rect& frame, float deg) {
    const int pad = std::max(1, static_cast<int>(std::lround(0.1 * static_cast<double>(deg))));
    return common::Rect{box.x + frame.x - pad, box.y + frame.y - pad,
                        box.width + pad * 2, box.height + pad * 2};
}

// tab_slide 证据：box/points 都是 TAB 裁片坐标，按 measure 阶段 tab_box 偏移平移到页面坐标；
// 折线点少于 2 个时只留 bbox（review_draw 退化为框）。
common::ReviewItem slide_review_item(const measure::Evidence& evidence,
                                     const common::Rect& frame) {
    common::ReviewItem item;
    item.kind = "slide";
    item.color = "#FFB300";
    item.label = evidence.label;
    item.bbox = offset_rect(evidence.box, frame);
    if (evidence.points.size() >= 2) {
        std::vector<common::PointF> points;
        points.reserve(evidence.points.size());
        for (const common::PointF& point : evidence.points) {
            points.push_back(common::PointF{point.x + static_cast<float>(frame.x),
                                            point.y + static_cast<float>(frame.y)});
        }
        item.polyline = std::move(points);
    }
    return item;
}

// tie/slur 弧：staff.json connectors 的 box/points 都是裁片坐标，按 staff 阶段偏移平移；
// 折线点少于 2 个时只留 bbox（review_draw 退化为框）。颜色按弧类型固定，label 为空。
common::ReviewItem connector_review_item(const measure::ConnectorMark& connector, int dx,
                                         int dy) {
    const bool slur = connector.kind == "slur";
    common::ReviewItem item;
    item.kind = slur ? "staff_slur" : "staff_tie";
    item.color = slur ? "#3D5AFE" : "#00BCD4";
    item.label = "";
    item.bbox = offset_rect(connector.box, common::Rect{dx, dy, 0, 0});
    if (connector.points.size() >= 2) {
        std::vector<common::PointF> points;
        points.reserve(connector.points.size());
        for (const common::PointF& point : connector.points) {
            points.push_back(common::PointF{point.x + static_cast<float>(dx),
                                            point.y + static_cast<float>(dy)});
        }
        item.polyline = std::move(points);
    }
    return item;
}

// V 行模式：purify 页内系统行顺序 = 拼接顺序（任意），skeleton 把 systems 按印刷小节号排好序；
// review 也必须按同一顺序重新分页，否则看图时页序/行序与 measure 结果不一致。
struct ReviewRow {
    int source_page{0};   // purified.pages 下标
    common::Rect band;    // 行矩形：band ∪ 本行 measure 框，已裁到页内
    int dest_page{0};     // 重排后的 review 页下标（0 起）
    int dest_y0{0};       // 该行在重排页内的顶部 y
};

// 需要重排 = skeleton 的 systems 顺序与 (page, band.y) 自然顺序不一致（P/S 恒一致）。
bool review_needs_row_relayout(const skeleton::SkeletonResult& skeleton) {
    const std::vector<skeleton::SystemLayout>& systems = skeleton.meta.systems;
    if (systems.size() < 2) {
        return false;
    }
    std::vector<std::size_t> natural(systems.size());
    for (std::size_t index = 0; index < natural.size(); ++index) {
        natural[index] = index;
    }
    std::stable_sort(natural.begin(), natural.end(),
                     [&systems](std::size_t left, std::size_t right) {
                         if (systems[left].page != systems[right].page) {
                             return systems[left].page < systems[right].page;
                         }
                         return systems[left].band.y < systems[right].band.y;
                     });
    for (std::size_t index = 0; index < natural.size(); ++index) {
        if (natural[index] != index) {
            return true;
        }
    }
    return false;
}

// 重排页目标高度：来源页高度中位数（只统计带系统的页），太矮时兜底 4000。
int review_row_page_height(const purify::PurifiedSet& purified,
                           const skeleton::SkeletonResult& skeleton) {
    std::vector<int> heights;
    for (const skeleton::SystemLayout& layout : skeleton.meta.systems) {
        if (layout.page < 0 || layout.page >= static_cast<int>(purified.pages.size())) {
            continue;
        }
        const common::Image& image = purified.pages[layout.page].image;
        if (!image.empty()) {
            heights.push_back(image.height);
        }
    }
    if (heights.empty()) {
        return 4000;
    }
    std::sort(heights.begin(), heights.end());
    return std::max(4000, heights[heights.size() / 2]);
}

// 按 skeleton 顺序把系统行分到 review 页；行矩形 = band ∪ 本行 measure 框（含印刷号行/裁片
// 纵向余量，否则行首的号行会被切掉）；越界/空行时返回 false（调用方退回旧布局）。
bool plan_review_rows(const purify::PurifiedSet& purified,
                      const skeleton::SkeletonResult& skeleton, int target_height,
                      std::vector<ReviewRow>* rows) {
    rows->clear();
    rows->reserve(skeleton.meta.systems.size());
    std::map<int, common::Rect> measure_boxes;
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto found = measure_boxes.find(crop.system);
        if (found == measure_boxes.end()) {
            measure_boxes.emplace(crop.system, crop.box);
        } else {
            found->second = common::unite(found->second, crop.box);
        }
    }
    int dest_page = 0;
    int dest_y = 0;
    int rows_in_page = 0;
    for (const skeleton::SystemLayout& layout : skeleton.meta.systems) {
        if (layout.page < 0 || layout.page >= static_cast<int>(purified.pages.size())) {
            return false;
        }
        const common::Image& image = purified.pages[layout.page].image;
        if (image.empty()) {
            return false;
        }
        common::Rect row_rect = layout.band;
        const auto box_it = measure_boxes.find(layout.index);
        if (box_it != measure_boxes.end()) {
            row_rect = common::unite(row_rect, box_it->second);
        }
        row_rect = common::intersect(row_rect,
                                     common::Rect{0, 0, image.width, image.height});
        if (row_rect.empty()) {
            return false;
        }
        if (rows_in_page > 0 && dest_y + row_rect.height > target_height) {
            ++dest_page;
            dest_y = 0;
            rows_in_page = 0;
        }
        ReviewRow row;
        row.source_page = layout.page;
        row.band = row_rect;
        row.dest_page = dest_page;
        row.dest_y0 = dest_y;
        rows->push_back(row);
        dest_y += row_rect.height;
        ++rows_in_page;
    }
    return !rows->empty();
}

// 把各行裁片纵向拼成重排页图；裁片/通道不齐时返回空，表示放弃重排。
std::vector<common::Image> compose_review_pages(const purify::PurifiedSet& purified,
                                                const std::vector<ReviewRow>& rows,
                                                int page_count) {
    std::vector<common::Image> pages(static_cast<std::size_t>(page_count));
    std::vector<int> widths(static_cast<std::size_t>(page_count), 0);
    std::vector<int> heights(static_cast<std::size_t>(page_count), 0);
    int channels = 0;
    for (const ReviewRow& row : rows) {
        const common::Image& source = purified.pages[row.source_page].image;
        if (channels == 0) {
            channels = source.channels;
        } else if (source.channels != channels) {
            return {};
        }
        widths[row.dest_page] = std::max(widths[row.dest_page], row.band.width);
        heights[row.dest_page] = std::max(heights[row.dest_page],
                                          row.dest_y0 + row.band.height);
    }
    for (int page = 0; page < page_count; ++page) {
        common::Image& image = pages[static_cast<std::size_t>(page)];
        image.width = widths[static_cast<std::size_t>(page)];
        image.height = heights[static_cast<std::size_t>(page)];
        image.channels = channels;
        if (image.width <= 0 || image.height <= 0 || channels <= 0) {
            return {};
        }
        image.pixels.assign(image.byte_size(), 255);
    }
    for (const ReviewRow& row : rows) {
        const common::Image& source = purified.pages[row.source_page].image;
        const common::Image strip = common::crop_region(source, row.band);
        if (strip.empty() || strip.channels != channels || strip.width != row.band.width ||
            strip.height != row.band.height) {
            return {};
        }
        common::Image& image = pages[static_cast<std::size_t>(row.dest_page)];
        for (int y = 0; y < strip.height; ++y) {
            std::copy(strip.row(y), strip.row(y) + strip.stride(),
                      image.row(row.dest_y0 + y));
        }
    }
    return pages;
}

// 行重排后的坐标平移：bbox 与全部几何折线/多边形一起平移。
void translate_review_item(common::ReviewItem& item, int dx, int dy) {
    item.bbox.x += dx;
    item.bbox.y += dy;
    const auto shift_points = [dx, dy](std::vector<common::PointF>& points) {
        for (common::PointF& point : points) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
    };
    if (item.quad.has_value()) {
        for (common::PointF& point : *item.quad) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
    }
    if (item.polyline.has_value()) {
        shift_points(*item.polyline);
    }
    if (item.points.has_value()) {
        shift_points(*item.points);
    }
}

// 页级标注（整页 content / 接缝线）没有天然归属行：夹到选中行的 band 内再平移，
// 保证 item 数量 1:1 不变、又不会在图外画出巨大的框。
void clamp_item_to_band(common::ReviewItem& item, const common::Rect& band) {
    const int band_bottom = band.y + band.height;
    if (item.bbox.y >= band.y && item.bbox.y + item.bbox.height <= band_bottom) {
        return;
    }
    const int top = std::clamp(item.bbox.y, band.y, std::max(band.y, band_bottom - 1));
    const int bottom = std::max(std::min(item.bbox.y + item.bbox.height, band_bottom), top + 1);
    item.bbox.y = top;
    item.bbox.height = bottom - top;
}

// 按行顺序重排 review 页：每个源 item 只归到竖向重叠最大的一行（1:1），
// 页级 content/seam 夹到该行 band 内；不走这条路径的层（P/S、purify 阶段）保持原输出。
std::vector<common::ReviewPage> relayout_review_pages(
    const std::vector<common::ReviewPage>& source_pages, const std::vector<ReviewRow>& rows,
    std::vector<common::Image> images, const char* stage_name) {
    const int page_count = static_cast<int>(images.size());
    std::vector<common::ReviewPage> pages(static_cast<std::size_t>(page_count));
    for (int page = 0; page < page_count; ++page) {
        common::ReviewPage& review = pages[static_cast<std::size_t>(page)];
        char name[80];
        std::snprintf(name, sizeof(name), "page_%03d.%s.review.png", page + 1, stage_name);
        review.file = name;
        review.image = std::move(images[static_cast<std::size_t>(page)]);
        review.draw_legend = false;
        review.footer.clear();
    }
    std::map<int, std::vector<std::size_t>> rows_by_source;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        rows_by_source[rows[index].source_page].push_back(index);
    }
    const auto row_for_bbox = [&rows, &rows_by_source](int source_page,
                                                       const common::Rect& bbox)
        -> std::optional<std::size_t> {
        const auto found = rows_by_source.find(source_page);
        if (found == rows_by_source.end()) {
            return std::nullopt;
        }
        std::optional<std::size_t> best;
        int best_overlap = 0;
        for (const std::size_t index : found->second) {
            const ReviewRow& row = rows[index];
            const int top = std::max(bbox.y, row.band.y);
            const int bottom = std::min(bbox.y + bbox.height, row.band.y + row.band.height);
            const int overlap = bottom - top;
            if (overlap > best_overlap) {
                best_overlap = overlap;
                best = index;
            }
        }
        if (!best.has_value()) {
            // 完全落在行间隙里的页级 item：归到最近的上一行/下一行，保持 1:1。
            int best_distance = 0;
            for (const std::size_t index : found->second) {
                const ReviewRow& row = rows[index];
                const int distance =
                    bbox.y >= row.band.y + row.band.height
                        ? bbox.y - (row.band.y + row.band.height)
                        : row.band.y - (bbox.y + bbox.height);
                if (!best.has_value() || distance < best_distance) {
                    best_distance = distance;
                    best = index;
                }
            }
        }
        return best;
    };
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const ReviewRow& row = rows[index];
        common::ReviewPage& review = pages[static_cast<std::size_t>(row.dest_page)];
        const int dx = -row.band.x;
        const int dy = row.dest_y0 - row.band.y;
        if (row.source_page < 0 ||
            row.source_page >= static_cast<int>(source_pages.size())) {
            continue;
        }
        for (const common::ReviewItem& source_item :
             source_pages[static_cast<std::size_t>(row.source_page)].items) {
            const auto target = row_for_bbox(row.source_page, source_item.bbox);
            if (target != index) {
                continue;
            }
            common::ReviewItem item = source_item;
            if (item.kind == "content" || item.kind == "seam") {
                clamp_item_to_band(item, row.band);
            }
            translate_review_item(item, dx, dy);
            review.items.push_back(std::move(item));
        }
    }
    return pages;
}

std::string clef_label(skeleton::Clef clef) {
    switch (clef) {
        case skeleton::Clef::kBass: return "B";
        case skeleton::Clef::kTreble: return "T";
        case skeleton::Clef::kUnknown: return "?";
    }
    return "?";
}

std::string signature_label(const skeleton::SignatureGlyph& glyph) {
    switch (glyph.kind) {
        case skeleton::SignatureKind::kClef:
            return clef_label(glyph.clef);
        case skeleton::SignatureKind::kKey:
            return glyph.fifths == 0
                       ? "K?"
                       : std::to_string(std::abs(glyph.fifths)) + (glyph.fifths > 0 ? "#" : "b");
        case skeleton::SignatureKind::kTime:
            return glyph.beats > 0 && glyph.beat_type > 0
                       ? std::to_string(glyph.beats) + "/" + std::to_string(glyph.beat_type)
                       : "T?";
    }
    return "?";
}

// 调/谱/拍号字形按真实框画（header 与系统内变更同色系；拍号沿用浅蓝）。
void add_signature_items(common::ReviewPage& review, const skeleton::SkeletonResult& skeleton,
                         int page_index) {
    for (const skeleton::SignatureGlyph& glyph : skeleton.meta.signature_glyphs) {
        if (glyph.page != page_index + 1) {
            continue;
        }
        const bool is_time = glyph.kind == skeleton::SignatureKind::kTime;
        const char* kind = glyph.kind == skeleton::SignatureKind::kClef
                               ? "signature_clef"
                               : (is_time ? "signature_time" : "signature_key");
        review.items.push_back(common::ReviewItem{
            kind, glyph.box, is_time ? "#00B0FF" : "#00E5FF", signature_label(glyph),
            std::nullopt, std::nullopt});
    }
}

}  // namespace

void write_single_measure_review(const skeleton::MeasureCrop& crop,
                                 const measure::StaffSymbols& symbols,
                                 const std::filesystem::path& path) {
    common::ReviewDoc doc;
    doc.layer = "staff";
    common::ReviewPage page;
    page.file = path.filename().string();
    // 单行：符号是 staff_image 坐标；多行：符号已是整格裁片坐标，底图用 crop.image。
    const bool multi_row = count_staff_rows(crop) > 1;
    if (multi_row) {
        page.image = crop.image;
    } else {
        page.image = crop.staff_image.empty() ? crop.image : crop.staff_image;
    }
    if (page.image.empty()) {
        return;
    }
    page.draw_legend = false;
    page.footer.clear();
    for (const measure::NoteHead& head : symbols.noteheads) {
        page.items.push_back(head_review_item(head, crop.deg, 0, 0));
    }
    for (const measure::Stem& stem : symbols.stems) {
        page.items.push_back(common::ReviewItem{"staff_line", stem.box, "#FF00FF", "",
                                                std::nullopt, std::nullopt});
    }
    for (const measure::BeamMark& beam : symbols.beams) {
        page.items.push_back(beam_review_item(beam, 0, 0));
    }
    for (const measure::FlagMark& flag : symbols.flags) {
        page.items.push_back(flag_review_item(flag, 0, 0));
    }
    for (const measure::Accidental& accidental : symbols.accidentals) {
        page.items.push_back(common::ReviewItem{"glyph", accidental.box, "#00FF00", "",
                                                std::nullopt, std::nullopt});
    }
    for (const measure::DotMark& dot : symbols.dots) {
        page.items.push_back(common::ReviewItem{"glyph", dot.box, "#00FF00", "",
                                                std::nullopt, std::nullopt});
    }
    for (const measure::ConnectorMark& connector : symbols.connectors) {
        page.items.push_back(connector_review_item(connector, 0, 0));
    }
    doc.pages.push_back(std::move(page));
    std::error_code ignored;
    std::filesystem::create_directories(path.parent_path(), ignored);
    (void)common::write_review(doc, path.parent_path());
    // 单小节图只借 write_review 画图；标注清单由页级 review 统一写进 json/，
    // 这里把临时 annotations.json 删掉，避免 unit 根目录再出现平铺 JSON。
    std::filesystem::remove(path.parent_path() / "annotations.json", ignored);
}

void write_page_review(const purify::PurifiedSet& purified,
                       const skeleton::SkeletonResult* skeleton,
                       const measure::MeasureResult* measure_result,
                       const std::vector<measure::StaffSymbols>* symbols,
                       ReviewStage stage,
                       const fs::path& dir) {
    std::map<int, const measure::MeasureData*> data_by_index;
    std::map<int, const measure::RestData*> rests_by_index;
    std::map<int, const measure::StaffSymbols*> symbols_by_index;
    if (symbols != nullptr) {
        for (const measure::StaffSymbols& item : *symbols) {
            symbols_by_index[item.index] = &item;
        }
    }
    if (measure_result != nullptr) {
        for (const measure::MeasureData& data : measure_result->measures) {
            data_by_index[data.index] = &data;
        }
        for (const measure::RestData& data : measure_result->rests) {
            rests_by_index[data.index] = &data;
        }
    }

    std::map<int, std::vector<const skeleton::MeasureCrop*>> crops_by_page;
    if (skeleton != nullptr) {
        for (const skeleton::MeasureCrop& crop : skeleton->measures) {
            crops_by_page[crop.page].push_back(&crop);
        }
    }

    common::ReviewDoc doc;
    doc.layer = stage == ReviewStage::kStaff ? "staff" : "measure";
    const char* stage_name =
        stage == ReviewStage::kPurify
            ? "purify"
            : (stage == ReviewStage::kSkeleton
                   ? "skeleton"
                   : (stage == ReviewStage::kStaff ? "staff" : "measure"));
    std::vector<common::ReviewPage> source_pages(purified.pages.size());
    std::vector<bool> source_ready(purified.pages.size(), false);
    for (std::size_t page_index = 0; page_index < purified.pages.size(); ++page_index) {
        const purify::PurifiedPage& page = purified.pages[page_index];
        if (page.image.empty()) {
            continue;
        }
        common::ReviewPage review;
        char name[80];
        std::snprintf(name, sizeof(name), "page_%03d.%s.review.png", page.index + 1,
                      stage_name);
        review.file = name;
        review.image = page.image;
        review.draw_legend = false;
        review.footer.clear();
        const auto found = crops_by_page.find(page.index);
        if (stage == ReviewStage::kStaff ||
            (stage == ReviewStage::kMeasure && !symbols_by_index.empty())) {
            if (found != crops_by_page.end()) {
                for (const skeleton::MeasureCrop* crop : found->second) {
                    const auto symbol_it = symbols_by_index.find(crop->index);
                    if (symbol_it == symbols_by_index.end()) {
                        continue;
                    }
                    // staff 符号相对 staff_image；header/签名切线可能让 staff_image 右移，
                    // 页面坐标 = measure.box + staff_local_box 偏移。
                    // 双 staff 行（钢琴）时 read_staff_symbols/read_rests 已把行偏移换算回
                    // 裁片坐标，这里不能再加 staff_local_box（否则整格平移 header 宽度）。
                    const bool multi_row = count_staff_rows(*crop) > 1;
                    const common::Rect staff_frame{
                        crop->box.x + (multi_row ? 0 : crop->staff_local_box.x),
                        crop->box.y + (multi_row ? 0 : crop->staff_local_box.y), 0, 0};
                    for (const measure::NoteHead& head : symbol_it->second->noteheads) {
                        review.items.push_back(
                            head_review_item(head, crop->deg, staff_frame.x, staff_frame.y));
                    }
                    for (const measure::Stem& stem : symbol_it->second->stems) {
                        review.items.push_back(common::ReviewItem{
                            "staff_line", offset_rect(stem.box, staff_frame), "#FF00FF", "",
                            std::nullopt, std::nullopt});
                    }
                    for (const measure::BeamMark& beam : symbol_it->second->beams) {
                        review.items.push_back(beam_review_item(beam, staff_frame.x, staff_frame.y));
                    }
                    for (const measure::FlagMark& flag : symbol_it->second->flags) {
                        review.items.push_back(flag_review_item(flag, staff_frame.x, staff_frame.y));
                    }
                    for (const measure::Accidental& accidental : symbol_it->second->accidentals) {
                        review.items.push_back(common::ReviewItem{
                            "glyph", offset_rect(accidental.box, staff_frame), "#00FF00", "",
                            std::nullopt, std::nullopt});
                    }
                    for (const measure::DotMark& dot : symbol_it->second->dots) {
                        review.items.push_back(common::ReviewItem{
                            "glyph", offset_rect(dot.box, staff_frame), "#00FF00", "",
                            std::nullopt, std::nullopt});
                    }
                    for (const measure::ConnectorMark& connector :
                         symbol_it->second->connectors) {
                        review.items.push_back(connector_review_item(
                            connector, staff_frame.x, staff_frame.y));
                    }
                }
            }
        }
        if (stage == ReviewStage::kStaff) {
            source_pages[page_index] = std::move(review);
            source_ready[page_index] = true;
            continue;
        }
        review.items.push_back(common::ReviewItem{
            "content", page.content, "#00FF66", "C", std::nullopt, std::nullopt});
        for (int seam_y : page.seams) {
            review.items.push_back(common::ReviewItem{
                "seam", common::Rect{0, seam_y, page.image.width, 1}, "#FFD400", "S",
                std::nullopt, std::nullopt});
        }
        if (skeleton != nullptr && stage != ReviewStage::kPurify) {
            add_signature_items(review, *skeleton, page.index);
            if (found != crops_by_page.end()) {
                for (const skeleton::MeasureCrop* crop : found->second) {
                    review.items.push_back(common::ReviewItem{
                        "measure", crop->box, "#40A9FF", "M" + std::to_string(crop->index),
                        std::nullopt, std::nullopt});
                }
            }
            // 行末 courtesy 拍号（浅蓝框）；系统内换拍拍号由 signature_glyphs 画，避免双框。
            for (const skeleton::TimeSigEvent& event : skeleton->meta.time_sig_events) {
                if (event.page != page.index + 1 ||
                    event.source != skeleton::TimeSigSource::kCourtesy) {
                    continue;
                }
                const std::string label =
                    event.beats > 0 && event.beat_type > 0
                        ? std::to_string(event.beats) + "/" + std::to_string(event.beat_type)
                        : "time?";
                review.items.push_back(common::ReviewItem{
                    "time_signature", event.box, "#00B0FF", label, std::nullopt,
                    std::nullopt});
            }
        }
        if (stage == ReviewStage::kMeasure && found != crops_by_page.end()) {
            for (const skeleton::MeasureCrop* crop : found->second) {
                const auto data_it = data_by_index.find(crop->index);
                if (data_it != data_by_index.end()) {
                    const common::Rect tab_frame =
                        crop->tab_box.empty() ? crop->box : crop->tab_box;
                    for (const measure::Evidence& evidence : data_it->second->evidence) {
                        if (evidence.kind == "tab_slide") {
                            // 滑音斜线：沿检测墨迹画橙色折线（有折线时不用 bbox 框）。
                            review.items.push_back(slide_review_item(evidence, tab_frame));
                            continue;
                        }
                        const bool digit = evidence.kind == "tab_digit";
                        const bool tie = evidence.kind == "tab_tie";
                        const bool mute = evidence.kind == "tab_mute";
                        std::string kind = "failure";
                        const char* color = "#FF3B30";
                        std::string label = "F";
                        if (digit) {
                            kind = "tab_digit";
                            color = "#F28C28";
                            label = evidence.label;
                        } else if (tie) {
                            kind = "tie";
                            color = "#00ACC1";
                            label = evidence.label;
                        } else if (mute) {
                            kind = "tab_mute";
                            color = "#8E24AA";
                            label = "X";
                        } else if (evidence.kind == "abstain" ||
                                   evidence.kind.rfind("abstain", 0) == 0 ||
                                   !evidence.label.empty()) {
                            // 不可读块：红框 + X + 原因（label 由 measure 层给）。
                            kind = "abstain";
                            label = evidence.label.empty() ? evidence.kind : evidence.label;
                        }
                        review.items.push_back(common::ReviewItem{
                            kind, padded_rect(evidence.box, tab_frame, crop->deg), color, label,
                            std::nullopt, std::nullopt});
                    }
                    if (data_it->second->abstain.has_value()) {
                        review.items.push_back(common::ReviewItem{
                            "abstain", crop->box, "#FF3B30",
                            "abstain " + data_it->second->abstain->reason, std::nullopt,
                            std::nullopt});
                    }
                }
                const auto rest_it = rests_by_index.find(crop->index);
                if (rest_it == rests_by_index.end()) {
                    continue;
                }
                if (rest_it->second->abstain.has_value()) {
                    review.items.push_back(common::ReviewItem{
                        "abstain", crop->box, "#FF3B30", "A", std::nullopt, std::nullopt});
                }
                const bool multi_row = count_staff_rows(*crop) > 1;
                const common::Rect staff_frame{
                    crop->box.x + (multi_row ? 0 : crop->staff_local_box.x),
                    crop->box.y + (multi_row ? 0 : crop->staff_local_box.y), 0, 0};
                for (const measure::StaffRest& rest : rest_it->second->rests) {
                    review.items.push_back(common::ReviewItem{
                        "rest", padded_rect(rest.box, staff_frame, crop->deg), "#00FFFF",
                        label_for_rest(rest), rest.confidence, std::nullopt});
                    for (const common::Rect& hook : rest.hook_boxes) {
                        review.items.push_back(common::ReviewItem{
                            "rest_hook", padded_rect(hook, staff_frame, crop->deg), "#00C4D6", "",
                            std::nullopt, std::nullopt});
                    }
                    for (const common::Rect& dot : rest.dot_boxes) {
                        review.items.push_back(common::ReviewItem{
                            "glyph", padded_rect(dot, staff_frame, crop->deg), "#00FF00", "",
                            std::nullopt, std::nullopt});
                    }
                }
            }
        }
        source_pages[page_index] = std::move(review);
        source_ready[page_index] = true;
    }

    // V 行模式：skeleton 已把系统按印刷小节号排序，review 也按这个顺序重排+重新分页；
    // P/S 或顺序本来就一致时保持旧的“一 purified 页一张图”输出。
    if (skeleton != nullptr && review_needs_row_relayout(*skeleton)) {
        const int target_height = review_row_page_height(purified, *skeleton);
        std::vector<ReviewRow> rows;
        if (plan_review_rows(purified, *skeleton, target_height, &rows)) {
            const int page_count = rows.back().dest_page + 1;
            std::vector<common::Image> images =
                compose_review_pages(purified, rows, page_count);
            if (!images.empty()) {
                doc.pages = relayout_review_pages(source_pages, rows, std::move(images),
                                                  stage_name);
            }
        }
        if (doc.pages.empty()) {
            std::fprintf(stderr, "aiaomr: review: row relayout skipped; source pages used\n");
        }
    }
    if (doc.pages.empty()) {
        for (std::size_t page_index = 0; page_index < source_pages.size(); ++page_index) {
            if (source_ready[page_index]) {
                doc.pages.push_back(std::move(source_pages[page_index]));
            }
        }
    }
    if (doc.pages.empty()) {
        return;
    }
    std::error_code ignored;
    fs::create_directories(dir, ignored);
    const auto result = common::write_review(doc, dir);
    if (!result) {
        std::fprintf(stderr, "aiaomr: page review failed: %s\n", result.error().message.c_str());
        return;
    }
    const fs::path annotations = dir / "annotations.json";
    if (fs::is_regular_file(annotations, ignored)) {
        // unit 根只放图和 md；JSON 统一进 json/ 子目录。
        const fs::path json_dir = dir / "json";
        fs::create_directories(json_dir, ignored);
        const fs::path target =
            json_dir / (std::string("annotations.") + stage_name + ".review.json");
        fs::remove(target, ignored);
        fs::rename(annotations, target, ignored);
    }
}

}  // namespace aiaomr::cli
