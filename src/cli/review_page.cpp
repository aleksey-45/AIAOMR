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
    // review 标签用紧凑休止缩写：r1/r2/r4/r8/r16/r32/r64（分母=时值）。
    const char* name = "?";
    switch (rest.kind) {
        case measure::RestKind::kWhole: name = "1"; break;
        case measure::RestKind::kHalf: name = "2"; break;
        case measure::RestKind::kQuarter: name = "4"; break;
        case measure::RestKind::kEighth: name = "8"; break;
        case measure::RestKind::kSixteenth: name = "16"; break;
        case measure::RestKind::kThirtySecond: name = "32"; break;
        case measure::RestKind::kSixtyFourth: name = "64"; break;
        case measure::RestKind::kUnknown: name = "?"; break;
    }
    std::string label = "r" + std::string(name) + " @L";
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
    for (common::PointF& point : *item.polyline) {
        point.x += static_cast<float>(dx);
        point.y += static_cast<float>(dy);
    }
    if (item.points.has_value()) {
        for (common::PointF& point : *item.points) {
            point.x += static_cast<float>(dx);
            point.y += static_cast<float>(dy);
        }
    }
    // bbox 必须由平移后的几何算（flag.box 是 staff_image 坐标，不能直接当页面坐标）；
    // 优先用墨迹点，其次中心线，最后才用平移后的 box 兜底。
    std::vector<common::PointF> extents;
    if (item.points.has_value() && !item.points->empty()) {
        extents = *item.points;
    } else if (!item.polyline->empty()) {
        extents = *item.polyline;
    }
    common::Rect bbox = offset_rect(flag.box, common::Rect{dx, dy, 0, 0});
    if (!extents.empty()) {
        float min_x = extents.front().x;
        float max_x = min_x;
        float min_y = extents.front().y;
        float max_y = min_y;
        for (const common::PointF& point : extents) {
            min_x = std::min(min_x, point.x);
            max_x = std::max(max_x, point.x);
            min_y = std::min(min_y, point.y);
            max_y = std::max(max_y, point.y);
        }
        bbox = common::Rect{static_cast<int>(std::lround(min_x)),
                            static_cast<int>(std::lround(min_y)),
                            std::max(1, static_cast<int>(std::lround(max_x - min_x))),
                            std::max(1, static_cast<int>(std::lround(max_y - min_y)))};
    }
    item.bbox = bbox;
    return item;
}

common::ReviewItem beam_review_item(const measure::BeamMark& beam, int dx, int dy) {
    common::ReviewItem item;
    item.kind = "beam";
    item.color = "#C77DFF";
    item.quad = beam.quad;
    float min_x = beam.quad[0].x + static_cast<float>(dx);
    float max_x = min_x;
    float min_y = beam.quad[0].y + static_cast<float>(dy);
    float max_y = min_y;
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
    int system{0};        // skeleton meta.systems 的 index
    int source_page{0};   // purified.pages 下标
    common::Rect rect;    // 行裁剪矩形（band ∪ 本行 measure/签名字形框，裁到页内）
    int dest_page{0};     // 重排后的 review 页下标（0 起）
    int dest_y0{0};       // 该行在重排页内的顶部 y
};

// 一个来源 purified 页的 review items 及其归属（item_systems[i] = 该 item 所属 skeleton
// system index；-1 = 页级标注如 content/seam）。重排时按归属确定性映射，不看坐标重叠。
struct SourceReview {
    common::ReviewPage page;
    std::vector<int> item_systems;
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

// 按 skeleton 顺序把系统行分到 review 页。行矩形只由 skeleton 自己的几何决定
// （band ∪ 本行 measure 框 ∪ 本行签名字形/拍号事件框，覆盖印刷号行与裁片纵向余量），
// 不依赖任何 item bbox；越界/空行时返回 false（调用方退回旧布局）。
bool plan_review_rows(const purify::PurifiedSet& purified,
                      const skeleton::SkeletonResult& skeleton, int target_height,
                      std::vector<ReviewRow>* rows) {
    rows->clear();
    rows->reserve(skeleton.meta.systems.size());
    std::map<int, common::Rect> system_rects;
    for (const skeleton::SystemLayout& layout : skeleton.meta.systems) {
        system_rects.emplace(layout.index, layout.band);
    }
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        const auto found = system_rects.find(crop.system);
        if (found == system_rects.end()) {
            return false;
        }
        found->second = common::unite(found->second, crop.box);
    }
    for (const skeleton::SignatureGlyph& glyph : skeleton.meta.signature_glyphs) {
        const auto found = system_rects.find(glyph.system);
        if (found != system_rects.end()) {
            found->second = common::unite(found->second, glyph.box);
        }
    }
    for (const skeleton::TimeSigEvent& event : skeleton.meta.time_sig_events) {
        const auto found = system_rects.find(event.system);
        if (found != system_rects.end()) {
            found->second = common::unite(found->second, event.box);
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
        const auto rect_it = system_rects.find(layout.index);
        if (rect_it == system_rects.end()) {
            return false;
        }
        const common::Rect row_rect =
            common::intersect(rect_it->second, common::Rect{0, 0, image.width, image.height});
        if (row_rect.empty()) {
            return false;
        }
        if (rows_in_page > 0 && dest_y + row_rect.height > target_height) {
            ++dest_page;
            dest_y = 0;
            rows_in_page = 0;
        }
        ReviewRow row;
        row.system = layout.index;
        row.source_page = layout.page;
        row.rect = row_rect;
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
        widths[row.dest_page] = std::max(widths[row.dest_page], row.rect.width);
        heights[row.dest_page] = std::max(heights[row.dest_page],
                                          row.dest_y0 + row.rect.height);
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
        const common::Image strip = common::crop_region(source, row.rect);
        if (strip.empty() || strip.channels != channels || strip.width != row.rect.width ||
            strip.height != row.rect.height) {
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

// 页级标注（整页 content / 接缝线）夹到目标行的 band 内再平移，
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

// 按 skeleton system 归属确定性重排（1:1）：每个 item 用创建时记录的 system 决定目标行，
// 页级 content/seam 归到该来源页在输出顺序里的第一行并夹紧；任何归属缺失返回空（退回旧布局）。
std::vector<common::ReviewPage> relayout_review_pages(
    const std::vector<SourceReview>& source_pages, const std::vector<ReviewRow>& rows,
    std::vector<common::Image> images, const char* stage_name) {
    if (images.empty()) {
        return {};
    }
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
    std::map<int, std::size_t> row_by_system;
    std::map<int, std::size_t> first_row_of_source;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        row_by_system.emplace(rows[index].system, index);
        if (first_row_of_source.find(rows[index].source_page) == first_row_of_source.end()) {
            first_row_of_source.emplace(rows[index].source_page, index);
        }
    }
    std::size_t total_items = 0;
    for (const SourceReview& source : source_pages) {
        if (source.item_systems.size() != source.page.items.size()) {
            return {};
        }
        total_items += source.page.items.size();
        for (const int system : source.item_systems) {
            if (system >= 0 && row_by_system.find(system) == row_by_system.end()) {
                return {};
            }
        }
    }
    std::size_t placed = 0;
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const ReviewRow& row = rows[index];
        if (row.source_page < 0 ||
            row.source_page >= static_cast<int>(source_pages.size())) {
            return {};
        }
        common::ReviewPage& review = pages[static_cast<std::size_t>(row.dest_page)];
        const int dx = -row.rect.x;
        const int dy = row.dest_y0 - row.rect.y;
        const SourceReview& source = source_pages[static_cast<std::size_t>(row.source_page)];
        for (std::size_t item_index = 0; item_index < source.page.items.size(); ++item_index) {
            if (source.item_systems[item_index] != row.system) {
                continue;
            }
            common::ReviewItem item = source.page.items[item_index];
            translate_review_item(item, dx, dy);
            review.items.push_back(std::move(item));
            ++placed;
        }
        if (first_row_of_source[row.source_page] == index) {
            // 页级标注没有系统归属：放在该来源页输出顺序的第一行。
            for (std::size_t item_index = 0; item_index < source.page.items.size();
                 ++item_index) {
                if (source.item_systems[item_index] >= 0) {
                    continue;
                }
                common::ReviewItem item = source.page.items[item_index];
                if (item.kind == "content" || item.kind == "seam") {
                    clamp_item_to_band(item, row.rect);
                }
                translate_review_item(item, dx, dy);
                review.items.push_back(std::move(item));
                ++placed;
            }
        }
    }
    if (placed != total_items) {
        return {};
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
// item_systems 与 review.items 一一对应记录所属 skeleton system，供行重排确定性归行。
void add_signature_items(common::ReviewPage& review, const skeleton::SkeletonResult& skeleton,
                         int page_index, std::vector<int>* item_systems) {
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
        item_systems->push_back(glyph.system);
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
                       const fs::path& dir,
                       std::size_t max_pages) {
    std::map<int, const measure::MeasureData*> data_by_index;
    std::map<int, const measure::RestData*> rests_by_index;
    std::map<int, const measure::CoverageAudit*> audits_by_index;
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
        for (const measure::CoverageAudit& audit : measure_result->audits) {
            audits_by_index[audit.index] = &audit;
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
    std::vector<SourceReview> source_pages(purified.pages.size());
    std::vector<bool> source_ready(purified.pages.size(), false);
    const std::size_t page_limit =
        max_pages == 0 ? purified.pages.size() : std::min(max_pages, purified.pages.size());
    for (std::size_t page_index = 0; page_index < page_limit; ++page_index) {
        const purify::PurifiedPage& page = purified.pages[page_index];
        if (page.image.empty()) {
            continue;
        }
        common::ReviewPage review;
        std::vector<int> item_systems;
        const auto add_item = [&review, &item_systems](common::ReviewItem item, int system) {
            review.items.push_back(std::move(item));
            item_systems.push_back(system);
        };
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
                        add_item(head_review_item(head, crop->deg, staff_frame.x,
                                                  staff_frame.y),
                                 crop->system);
                    }
                    for (const measure::Stem& stem : symbol_it->second->stems) {
                        add_item(common::ReviewItem{
                                     "staff_line", offset_rect(stem.box, staff_frame),
                                     "#FF00FF", "", std::nullopt, std::nullopt},
                                 crop->system);
                    }
                    for (const measure::BeamMark& beam : symbol_it->second->beams) {
                        add_item(beam_review_item(beam, staff_frame.x, staff_frame.y),
                                 crop->system);
                    }
                    for (const measure::FlagMark& flag : symbol_it->second->flags) {
                        add_item(flag_review_item(flag, staff_frame.x, staff_frame.y),
                                 crop->system);
                    }
                    for (const measure::Accidental& accidental : symbol_it->second->accidentals) {
                        add_item(common::ReviewItem{
                                     "glyph", offset_rect(accidental.box, staff_frame),
                                     "#00FF00", "", std::nullopt, std::nullopt},
                                 crop->system);
                    }
                    for (const measure::DotMark& dot : symbol_it->second->dots) {
                        add_item(common::ReviewItem{
                                     "glyph", offset_rect(dot.box, staff_frame), "#00FF00", "",
                                     std::nullopt, std::nullopt},
                                 crop->system);
                    }
                    for (const measure::ConnectorMark& connector :
                         symbol_it->second->connectors) {
                        add_item(connector_review_item(connector, staff_frame.x,
                                                       staff_frame.y),
                                 crop->system);
                    }
                }
            }
        }
        if (stage == ReviewStage::kStaff) {
            source_pages[page_index].page = std::move(review);
            source_pages[page_index].item_systems = std::move(item_systems);
            source_ready[page_index] = true;
            continue;
        }
        add_item(common::ReviewItem{"content", page.content, "#00FF66", "C", std::nullopt,
                                    std::nullopt},
                 -1);
        for (int seam_y : page.seams) {
            add_item(common::ReviewItem{"seam",
                                        common::Rect{0, seam_y, page.image.width, 1},
                                        "#FFD400", "S", std::nullopt, std::nullopt},
                     -1);
        }
        if (skeleton != nullptr && stage != ReviewStage::kPurify) {
            add_signature_items(review, *skeleton, page.index, &item_systems);
            if (found != crops_by_page.end()) {
                for (const skeleton::MeasureCrop* crop : found->second) {
                    add_item(common::ReviewItem{
                                 "measure", crop->box, "#40A9FF",
                                 "M" + std::to_string(crop->index), std::nullopt,
                                 std::nullopt},
                             crop->system);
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
                add_item(common::ReviewItem{"time_signature", event.box, "#00B0FF", label,
                                            std::nullopt, std::nullopt},
                         event.system);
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
                            add_item(slide_review_item(evidence, tab_frame), crop->system);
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
                        add_item(common::ReviewItem{
                                     kind, padded_rect(evidence.box, tab_frame, crop->deg),
                                     color, label, std::nullopt, std::nullopt},
                                 crop->system);
                    }
                    if (data_it->second->abstain.has_value()) {
                        add_item(common::ReviewItem{
                                     "abstain", crop->box, "#FF3B30",
                                     "abstain " + data_it->second->abstain->reason,
                                     std::nullopt, std::nullopt},
                                 crop->system);
                    }
                }
                // 残差墨迹审计候选：只在非空时画红框；P/hanabi 候选为 0 时输出逐字节不变。
                const auto audit_it = audits_by_index.find(crop->index);
                if (audit_it != audits_by_index.end()) {
                    for (const measure::ResidualCandidate& candidate :
                         audit_it->second->candidates) {
                        const std::string label =
                            "uncovered " +
                            std::string(measure::residual_guess_name(candidate.guess));
                        add_item(common::ReviewItem{
                                     "abstain", offset_rect(candidate.box, crop->box),
                                     "#FF3B30", label, std::nullopt, std::nullopt},
                                 crop->system);
                    }
                }
                const auto rest_it = rests_by_index.find(crop->index);
                if (rest_it == rests_by_index.end()) {
                    continue;
                }
                if (rest_it->second->abstain.has_value()) {
                    add_item(common::ReviewItem{"abstain", crop->box, "#FF3B30", "A",
                                                std::nullopt, std::nullopt},
                             crop->system);
                }
                const bool multi_row = count_staff_rows(*crop) > 1;
                const common::Rect staff_frame{
                    crop->box.x + (multi_row ? 0 : crop->staff_local_box.x),
                    crop->box.y + (multi_row ? 0 : crop->staff_local_box.y), 0, 0};
                for (const measure::StaffRest& rest : rest_it->second->rests) {
                    add_item(common::ReviewItem{
                                 "rest", padded_rect(rest.box, staff_frame, crop->deg),
                                 "#00FFFF", label_for_rest(rest), rest.confidence,
                                 std::nullopt},
                             crop->system);
                    for (const common::Rect& hook : rest.hook_boxes) {
                        add_item(common::ReviewItem{
                                     "rest_hook",
                                     padded_rect(hook, staff_frame, crop->deg), "#00C4D6",
                                     "", std::nullopt, std::nullopt},
                                 crop->system);
                    }
                    for (const common::Rect& dot : rest.dot_boxes) {
                        add_item(common::ReviewItem{
                                     "glyph", padded_rect(dot, staff_frame, crop->deg),
                                     "#00FF00", "", std::nullopt, std::nullopt},
                                 crop->system);
                    }
                }
            }
        }
        source_pages[page_index].page = std::move(review);
        source_pages[page_index].item_systems = std::move(item_systems);
        source_ready[page_index] = true;
    }

    // V 行模式：skeleton 已把系统按印刷小节号排序，review 也按这个顺序重排+重新分页；
    // P/S 或顺序本来就一致时保持旧的“一 purified 页一张图”输出。
    if (max_pages == 0 && skeleton != nullptr && review_needs_row_relayout(*skeleton)) {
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
                doc.pages.push_back(std::move(source_pages[page_index].page));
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
