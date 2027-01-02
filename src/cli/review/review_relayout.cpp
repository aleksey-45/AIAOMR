#include "review_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "review_index.hpp"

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

// V 的 purify 页是逐行截图拼出来的长条：review 一律按行拆开重新分页，
// 页高上限 = 页宽 × 该比例（上限不是目标高度；行不拆分，单行超高自成一页）。
// 高度上限按宽度的比例给，避免 review 图变成超长卷轴、也不写死绝对 px。
constexpr double kReviewPageHeightRatio = 1.5;

int review_page_height_cap(int page_width) {
    return static_cast<int>(std::lround(page_width * kReviewPageHeightRatio));
}

// 行分页状态：按 skeleton 顺序累加行高；页高上限 = 本页行宽 × kReviewPageHeightRatio，
// 超限换页、行不拆；整批 plan_review_rows 与增量 writer 共用同一翻页公式。
struct ReviewRowPager {
    int dest_page{0};
    int dest_y{0};
    int rows_in_page{0};
    int page_width{0};

    ReviewRow place(int system, int source_page, const common::Rect& row_rect) {
        const int height_cap = review_page_height_cap(page_width);
        if (rows_in_page > 0 && dest_y + row_rect.height > height_cap) {
            ++dest_page;
            dest_y = 0;
            rows_in_page = 0;
            page_width = 0;
        }
        ReviewRow row;
        row.system = system;
        row.source_page = source_page;
        row.rect = row_rect;
        row.dest_page = dest_page;
        row.dest_y0 = dest_y;
        dest_y += row_rect.height;
        ++rows_in_page;
        page_width = std::max(page_width, row_rect.width);
        return row;
    }
};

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
        system_rects.emplace(layout.index, review_system_row_rect(layout, measures, meta));
    }
    for (const skeleton::MeasureCrop& crop : measures) {
        if (system_rects.find(crop.system) == system_rects.end()) {
            return false;
        }
    }
    ReviewRowPager pager;
    for (const skeleton::SystemLayout& layout : meta.systems) {
        if (layout.page < 0 || layout.page >= static_cast<int>(pages.size())) {
            return false;
        }
        const common::Image& image = pages[layout.page].image;
        if (image.empty()) {
            return false;
        }
        const common::Rect row_rect = common::intersect(
            system_rects.find(layout.index)->second, common::Rect{0, 0, image.width, image.height});
        if (row_rect.empty()) {
            return false;
        }
        rows->push_back(pager.place(layout.index, layout.page, row_rect));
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

// 取一行的 items 追加到目标页：本行 system 的 items（源页顺序），源页首行再补页级 items
// （负 system，如 seam/ purify 框）；seam 先夹到行内再与全部几何一起平移。整批与增量 writer
// 共用同一顺序与坐标口径。
void append_row_items(const SourceReview& source, const ReviewRow& row, bool first_row,
                      std::vector<common::ReviewItem>* out) {
    const auto append = [&](bool page_level) {
        for (std::size_t index = 0; index < source.page.items.size(); ++index) {
            const int system = source.item_systems[index];
            if (page_level ? (system >= 0) : (system != row.system)) {
                continue;
            }
            common::ReviewItem item = source.page.items[index];
            if (item.kind == "seam") {
                clamp_item_to_band(item, row.rect);
            }
            translate_review_item(item, -row.rect.x, row.dest_y0 - row.rect.y);
            out->push_back(std::move(item));
        }
    };
    append(false);
    if (first_row) {
        append(true);
    }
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
        const SourceReview& source = source_pages[static_cast<std::size_t>(row.source_page)];
        const auto first_row = first_row_of_source.find(row.source_page);
        const std::size_t before = review.items.size();
        append_row_items(source, row,
                         first_row != first_row_of_source.end() && first_row->second == index,
                         &review.items);
        placed += review.items.size() - before;
    }
    if (placed != total_items) {
        return {};
    }
    return pages;
}

} // namespace aiaomr::cli::review_detail

namespace aiaomr::cli {

namespace {

namespace fs = std::filesystem;

using review_detail::append_row_items;
using review_detail::build_source_pages;
using review_detail::review_page_height_cap;
using review_detail::review_system_row_rect;
using review_detail::ReviewRow;
using review_detail::ReviewRowPager;
using review_detail::SourceReview;

common::Error relayout_error(std::string message) {
    return common::make_error(common::ErrorCode::kToolError, std::move(message));
}

} // namespace

struct RowRelayoutReviewWriter::Impl {
    Impl(ReviewStage stage_in, fs::path dir_in)
        : stage(stage_in), dir(std::move(dir_in)), stage_name(review_stage_name(stage_in)),
          layer(review_stage_layer(stage_in)) {}

    ReviewStage stage;
    fs::path dir;
    const char* stage_name;
    const char* layer;

    bool finished{false};
    std::optional<common::Error> failure;

    // 已规划的行（meta.systems 顺序）与翻页状态（与 plan_review_rows 同公式）。
    std::vector<ReviewRow> rows;
    std::map<int, std::size_t> row_by_system;
    std::map<int, std::size_t> first_row_of_source; // 源页（全局 page.index）→ 该页首行下标
    std::size_t next_system{0};                     // meta.systems 中下一待规划位置
    int next_page_offset{0};                        // 下一窗口要求的起始全局页
    ReviewRowPager pager;
    int channels{0};

    // 当前目标页：行按 dest_page 顺序到达，可跨窗口累积；换目标页或 finish 时写出。
    int open_dest_page{-1};
    common::Image open_image;
    std::vector<common::ReviewItem> open_items;
    bool wrote_any{false};

    // 记录首个失败并置失败态：之后任何调用直接返回该错误且不再写盘。
    common::Error fail(common::Error error) {
        if (!failure.has_value()) {
            failure = error;
        }
        return *failure;
    }

    // 写出当前目标页（PNG + 逐页 annotations 发布/合并）；清空当前页状态。
    common::Result<common::ReviewRenderStats> flush_open_page() {
        if (open_dest_page < 0) {
            return common::ReviewRenderStats{};
        }
        common::ReviewDoc doc;
        doc.layer = layer;
        common::ReviewPage page;
        char name[96];
        std::snprintf(name, sizeof(name), "page_%03d.%s.review.png", open_dest_page + 1,
                      stage_name);
        page.file = name;
        page.image = std::move(open_image);
        page.items = std::move(open_items);
        page.draw_legend = false;
        page.footer.clear();
        doc.pages.push_back(std::move(page));
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (ec) {
            return fail(relayout_error("cannot create review dir: " + dir.string()));
        }
        auto written = common::write_review_moving(doc, dir);
        if (!written) {
            return fail(written.error());
        }
        if (auto published = review_detail::publish_review_annotations(dir, stage_name, wrote_any);
            !published) {
            return fail(published.error());
        }
        wrote_any = true;
        open_dest_page = -1;
        open_image = common::Image{};
        open_items.clear();
        return written.take();
    }

    common::Result<common::ReviewRenderStats> append_window(const ReviewWindow& window,
                                                            int page_offset) {
        if (failure.has_value()) {
            return *failure;
        }
        if (finished) {
            return fail(relayout_error("review relayout writer: append after finish"));
        }
        if (window.meta == nullptr) {
            return fail(relayout_error("review relayout writer: window has no meta"));
        }
        if (page_offset != next_page_offset) {
            return fail(relayout_error("review relayout writer: expected page_offset " +
                                       std::to_string(next_page_offset) + ", got " +
                                       std::to_string(page_offset)));
        }
        const std::size_t window_pages = window.pages.size();
        if (window_pages == 0) {
            return common::ReviewRenderStats{};
        }
        const int window_end = page_offset + static_cast<int>(window_pages);
        for (std::size_t local = 0; local < window_pages; ++local) {
            const purify::PurifiedPage& page = window.pages[local];
            if (page.image.empty()) {
                return fail(relayout_error("review relayout writer: page " +
                                           std::to_string(page_offset + local) + " has no image"));
            }
            if (page.index != page_offset + static_cast<int>(local)) {
                return fail(
                    relayout_error("review relayout writer: window page slice index mismatch at " +
                                   std::to_string(page_offset + local)));
            }
        }
        const skeleton::ScoreMeta& meta = *window.meta;
        // meta.systems 是增量前缀（skeleton 按页追加，不重排）；已规划前缀必须保持不变。
        if (next_system > meta.systems.size()) {
            return fail(relayout_error("review relayout writer: meta.systems shrank"));
        }
        for (std::size_t index = 0; index < next_system; ++index) {
            if (meta.systems[index].index != rows[index].system) {
                return fail(relayout_error("review relayout writer: meta.systems reordered"));
            }
        }
        // crop 必须属于本窗口页上的 system（与整批 plan_review_rows 的输入一致）。
        std::map<int, const skeleton::SystemLayout*> layout_by_index;
        for (const skeleton::SystemLayout& layout : meta.systems) {
            layout_by_index.emplace(layout.index, &layout);
        }
        for (const skeleton::MeasureCrop& crop : window.measures) {
            if (crop.page < page_offset || crop.page >= window_end) {
                return fail(relayout_error("review relayout writer: crop " +
                                           std::to_string(crop.index) + " is outside the window"));
            }
            const auto layout = layout_by_index.find(crop.system);
            if (layout == layout_by_index.end()) {
                return fail(relayout_error(
                    "review relayout writer: crop " + std::to_string(crop.index) + " system " +
                    std::to_string(crop.system) + " is not in meta.systems"));
            }
            if (layout->second->page != crop.page) {
                return fail(relayout_error("review relayout writer: crop " +
                                           std::to_string(crop.index) + " page/system mismatch"));
            }
        }
        // 1) 规划本窗口页上的 systems（按 meta.systems 顺序追加行；翻页共用 ReviewRowPager）。
        const std::size_t rows_begin = rows.size();
        while (next_system < meta.systems.size()) {
            const skeleton::SystemLayout& layout = meta.systems[next_system];
            if (layout.page < page_offset) {
                return fail(relayout_error("review relayout writer: system " +
                                           std::to_string(layout.index) +
                                           " appeared after its page window"));
            }
            if (layout.page >= window_end) {
                break;
            }
            const std::size_t local = static_cast<std::size_t>(layout.page - page_offset);
            const common::Image& image = window.pages[local].image;
            const common::Rect row_rect =
                common::intersect(review_system_row_rect(layout, window.measures, meta),
                                  common::Rect{0, 0, image.width, image.height});
            if (row_rect.empty()) {
                return fail(relayout_error("review relayout writer: empty row for system " +
                                           std::to_string(layout.index)));
            }
            first_row_of_source.emplace(layout.page, rows.size());
            row_by_system.emplace(layout.index, rows.size());
            rows.push_back(pager.place(layout.index, layout.page, row_rect));
            ++next_system;
        }
        for (std::size_t index = next_system; index < meta.systems.size(); ++index) {
            if (meta.systems[index].page < window_end) {
                return fail(relayout_error(
                    "review relayout writer: meta.systems order is not page-ordered"));
            }
        }
        // 2) 本窗口源页 items（与整批 build_source_pages 同口径；每页 items 与 system
        // 归属一一对应）。
        auto [source_pages, source_ready] =
            build_source_pages(window.pages, &meta, window.measures, window.cells, window.symbols,
                               window.staff_rows, stage, stage_name, /*page_limit=*/0);
        if (source_pages.size() != window_pages || source_ready.size() != window_pages) {
            return fail(relayout_error("review relayout writer: source page count mismatch"));
        }
        for (std::size_t local = 0; local < window_pages; ++local) {
            if (!source_ready[local]) {
                return fail(relayout_error("review relayout writer: page " +
                                           std::to_string(page_offset + local) +
                                           " has no source items"));
            }
            const SourceReview& source = source_pages[local];
            if (source.item_systems.size() != source.page.items.size()) {
                return fail(relayout_error("review relayout writer: item system table mismatch"));
            }
            const int global_page = window.pages[local].index;
            bool has_page_level = false;
            for (std::size_t item_index = 0; item_index < source.page.items.size(); ++item_index) {
                const int system = source.item_systems[item_index];
                if (system < 0) {
                    has_page_level = true;
                    continue;
                }
                // 整批 relayout 只从 row.source_page 取该 system 的 items：system 必须属于本页。
                const auto found = row_by_system.find(system);
                if (found == row_by_system.end() ||
                    rows[found->second].source_page != global_page) {
                    return fail(relayout_error(
                        "review relayout writer: item system " + std::to_string(system) +
                        " does not map to a row on page " + std::to_string(global_page)));
                }
            }
            if (has_page_level &&
                first_row_of_source.find(global_page) == first_row_of_source.end()) {
                return fail(relayout_error("review relayout writer: page " +
                                           std::to_string(global_page) + " has items but no row"));
            }
        }
        // 所有行条带 channels 必须一致（整批 compose_review_pages 否则放弃重排）。
        int new_channels = channels;
        for (std::size_t ri = rows_begin; ri < rows.size(); ++ri) {
            const ReviewRow& row = rows[ri];
            const int row_channels =
                window.pages[static_cast<std::size_t>(row.source_page - page_offset)]
                    .image.channels;
            if (new_channels == 0) {
                new_channels = row_channels;
            } else if (row_channels != new_channels) {
                return fail(relayout_error("review relayout writer: source page channels differ"));
            }
        }
        channels = new_channels;
        // 3) 放置本窗口新增行的 items 并按行条带增量拼目标页（校验全部通过后才写盘）。
        common::ReviewRenderStats stats;
        for (std::size_t ri = rows_begin; ri < rows.size(); ++ri) {
            const ReviewRow& row = rows[ri];
            const std::size_t local = static_cast<std::size_t>(row.source_page - page_offset);
            if (row.dest_page != open_dest_page) {
                auto flushed = flush_open_page();
                if (!flushed) {
                    return flushed.error();
                }
                stats.total_ms += flushed.value().total_ms;
                stats.pages += flushed.value().pages;
                open_dest_page = row.dest_page;
            }
            const SourceReview& source = source_pages[local];
            // 页级 items 放在该源页第一行（与 relayout_review_pages 的 first_row_of_source
            // 同口径）。
            const auto first_row = first_row_of_source.find(row.source_page);
            append_row_items(source, row,
                             first_row != first_row_of_source.end() && first_row->second == ri,
                             &open_items);
            const common::Image& source_image = window.pages[local].image;
            const common::Image strip = common::crop_region(source_image, row.rect);
            if (strip.empty() || strip.channels != channels || strip.width != row.rect.width ||
                strip.height != row.rect.height) {
                return fail(relayout_error("review relayout writer: cannot crop row strip"));
            }
            const int new_width = std::max(open_image.width, row.rect.width);
            const int new_height = row.dest_y0 + row.rect.height;
            if (open_image.empty()) {
                open_image.width = new_width;
                open_image.height = new_height;
                open_image.channels = channels;
                open_image.pixels.assign(open_image.byte_size(), 255);
            } else if (new_width != open_image.width || new_height != open_image.height) {
                common::Image grown;
                grown.width = new_width;
                grown.height = new_height;
                grown.channels = channels;
                grown.pixels.assign(grown.byte_size(), 255);
                for (int y = 0; y < open_image.height; ++y) {
                    std::copy(open_image.row(y), open_image.row(y) + open_image.stride(),
                              grown.row(y));
                }
                open_image = std::move(grown);
            }
            for (int y = 0; y < strip.height; ++y) {
                std::copy(strip.row(y), strip.row(y) + strip.stride(),
                          open_image.row(row.dest_y0 + y));
            }
        }
        next_page_offset = window_end;
        return stats;
    }

    common::Result<common::ReviewRenderStats> finish() {
        if (failure.has_value()) {
            return *failure;
        }
        if (finished) {
            return fail(relayout_error("review relayout writer: finish called twice"));
        }
        if (rows.empty()) {
            return fail(relayout_error("review relayout writer: no systems planned"));
        }
        auto flushed = flush_open_page();
        if (!flushed) {
            return flushed.error();
        }
        finished = true;
        return flushed;
    }
};

RowRelayoutReviewWriter::RowRelayoutReviewWriter(ReviewStage stage, std::filesystem::path dir)
    : impl_(std::make_unique<Impl>(stage, std::move(dir))) {}

RowRelayoutReviewWriter::~RowRelayoutReviewWriter() = default;
RowRelayoutReviewWriter::RowRelayoutReviewWriter(RowRelayoutReviewWriter&&) noexcept = default;
RowRelayoutReviewWriter&
RowRelayoutReviewWriter::operator=(RowRelayoutReviewWriter&&) noexcept = default;

common::Result<common::ReviewRenderStats>
RowRelayoutReviewWriter::append_window(const ReviewWindow& window, int page_offset) {
    if (!impl_) {
        return relayout_error("review relayout writer: moved-from writer");
    }
    return impl_->append_window(window, page_offset);
}

common::Result<common::ReviewRenderStats> RowRelayoutReviewWriter::finish() {
    if (!impl_) {
        return relayout_error("review relayout writer: moved-from writer");
    }
    return impl_->finish();
}

} // namespace aiaomr::cli
