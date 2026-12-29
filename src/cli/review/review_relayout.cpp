#include "review_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::cli::review_detail {

// 需要重排 = skeleton 的 systems 顺序与 (page, band.y) 自然顺序不一致（P/S 恒一致）。
bool review_needs_row_relayout(const skeleton::ScoreMeta& meta) {
    const std::vector<skeleton::SystemLayout>& systems = meta.systems;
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

common::Rect review_system_row_rect(const skeleton::SystemLayout& layout,
                                    std::span<const skeleton::MeasureCrop> measures,
                                    const skeleton::ScoreMeta& meta) {
    common::Rect rect = layout.band;
    for (const skeleton::MeasureCrop& crop : measures) {
        if (crop.system == layout.index) {
            rect = common::unite(rect, crop.box);
        }
    }
    for (const skeleton::SignatureGlyph& glyph : meta.signature_glyphs) {
        if (glyph.system == layout.index) {
            rect = common::unite(rect, glyph.box);
        }
    }
    for (const skeleton::TimeSigEvent& event : meta.time_sig_events) {
        if (event.system == layout.index) {
            rect = common::unite(rect, event.box);
        }
    }
    return rect;
}

int seam_system_for_y(const skeleton::ScoreMeta& meta,
                      std::span<const skeleton::MeasureCrop> measures, int page_index,
                      int page_height, int seam_y) {
    int best_system = -1;
    int best_distance = 0;
    const int limit = std::max(1, page_height);
    for (const skeleton::SystemLayout& layout : meta.systems) {
        if (layout.page != page_index) {
            continue;
        }
        const common::Rect raw = review_system_row_rect(layout, measures, meta);
        const int top = std::clamp(raw.y, 0, limit - 1);
        const int bottom = std::clamp(raw.y + raw.height, top + 1, limit);
        const int distance =
            seam_y < top ? top - seam_y : (seam_y >= bottom ? seam_y - (bottom - 1) : 0);
        if (best_system < 0 || distance < best_distance) {
            best_system = layout.index;
            best_distance = distance;
        }
    }
    return best_system;
}

int review_page_height_cap(int page_width) {
    return static_cast<int>(std::lround(page_width * kReviewPageHeightRatio));
}

// 按 skeleton 顺序把系统行分到 review 页。行矩形只由 skeleton 自己的几何决定
// （band ∪ 本行 measure 框 ∪ 本行签名字形/拍号事件框，覆盖印刷号行与裁片纵向余量），
// 不依赖任何 item bbox；越界/空行时返回 false（调用方退回旧布局）。
// 分页：页高上限 = 本页行宽 × kReviewPageHeightRatio（上限不是目标高度），逐行累加超过即
// 换页；行永不拆开，单行超高时自成一页（不裁行）。
bool plan_review_rows(std::span<const purify::PurifiedPage> pages, const skeleton::ScoreMeta& meta,
                      std::span<const skeleton::MeasureCrop> measures,
                      std::vector<ReviewRow>* rows) {
    rows->clear();
    rows->reserve(meta.systems.size());
    std::map<int, common::Rect> system_rects;
    for (const skeleton::SystemLayout& layout : meta.systems) {
        system_rects.emplace(layout.index, layout.band);
    }
    for (const skeleton::MeasureCrop& crop : measures) {
        const auto found = system_rects.find(crop.system);
        if (found == system_rects.end()) {
            return false;
        }
        found->second = common::unite(found->second, crop.box);
    }
    for (const skeleton::SignatureGlyph& glyph : meta.signature_glyphs) {
        const auto found = system_rects.find(glyph.system);
        if (found != system_rects.end()) {
            found->second = common::unite(found->second, glyph.box);
        }
    }
    for (const skeleton::TimeSigEvent& event : meta.time_sig_events) {
        const auto found = system_rects.find(event.system);
        if (found != system_rects.end()) {
            found->second = common::unite(found->second, event.box);
        }
    }
    int dest_page = 0;
    int dest_y = 0;
    int rows_in_page = 0;
    int page_width = 0;
    for (const skeleton::SystemLayout& layout : meta.systems) {
        if (layout.page < 0 || layout.page >= static_cast<int>(pages.size())) {
            return false;
        }
        const common::Image& image = pages[layout.page].image;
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
        const int height_cap = review_page_height_cap(page_width);
        if (rows_in_page > 0 && dest_y + row_rect.height > height_cap) {
            ++dest_page;
            dest_y = 0;
            rows_in_page = 0;
            page_width = 0;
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
        page_width = std::max(page_width, row_rect.width);
    }
    return !rows->empty();
}

// 把各行裁片纵向拼成重排页图；裁片/通道不齐时返回空，表示放弃重排。
std::vector<common::Image> compose_review_pages(std::span<const purify::PurifiedPage> pages,
                                                const std::vector<ReviewRow>& rows,
                                                int page_count) {
    std::vector<common::Image> out_pages(static_cast<std::size_t>(page_count));
    std::vector<int> widths(static_cast<std::size_t>(page_count), 0);
    std::vector<int> heights(static_cast<std::size_t>(page_count), 0);
    int channels = 0;
    for (const ReviewRow& row : rows) {
        const common::Image& source = pages[row.source_page].image;
        if (channels == 0) {
            channels = source.channels;
        } else if (source.channels != channels) {
            return {};
        }
        widths[row.dest_page] = std::max(widths[row.dest_page], row.rect.width);
        heights[row.dest_page] = std::max(heights[row.dest_page], row.dest_y0 + row.rect.height);
    }
    for (int page = 0; page < page_count; ++page) {
        common::Image& image = out_pages[static_cast<std::size_t>(page)];
        image.width = widths[static_cast<std::size_t>(page)];
        image.height = heights[static_cast<std::size_t>(page)];
        image.channels = channels;
        if (image.width <= 0 || image.height <= 0 || channels <= 0) {
            return {};
        }
        image.pixels.assign(image.byte_size(), 255);
    }
    for (const ReviewRow& row : rows) {
        const common::Image& source = pages[row.source_page].image;
        const common::Image strip = common::crop_region(source, row.rect);
        if (strip.empty() || strip.channels != channels || strip.width != row.rect.width ||
            strip.height != row.rect.height) {
            return {};
        }
        common::Image& image = out_pages[static_cast<std::size_t>(row.dest_page)];
        for (int y = 0; y < strip.height; ++y) {
            std::copy(strip.row(y), strip.row(y) + strip.stride(), image.row(row.dest_y0 + y));
        }
    }
    return out_pages;
}

// 按 skeleton system 归属确定性重排（1:1）：每个 item 用创建时记录的 system 决定目标行，
// 页级 content/seam 归到该来源页在输出顺序里的第一行并夹紧；任何归属缺失返回空（退回旧布局）。
std::vector<common::ReviewPage> relayout_review_pages(const std::vector<SourceReview>& source_pages,
                                                      const std::vector<ReviewRow>& rows,
                                                      std::vector<common::Image> images,
                                                      const char* stage_name) {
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
        if (row.source_page < 0 || row.source_page >= static_cast<int>(source_pages.size())) {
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
            if (item.kind == "seam")
                clamp_item_to_band(item, row.rect);
            translate_review_item(item, dx, dy);
            review.items.push_back(std::move(item));
            ++placed;
        }
        if (first_row_of_source[row.source_page] == index) {
            // 页级标注没有系统归属：放在该来源页输出顺序的第一行。
            for (std::size_t item_index = 0; item_index < source.page.items.size(); ++item_index) {
                if (source.item_systems[item_index] >= 0) {
                    continue;
                }
                common::ReviewItem item = source.page.items[item_index];
                if (item.kind == "seam") {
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

} // namespace aiaomr::cli::review_detail
