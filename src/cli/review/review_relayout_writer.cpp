#include "review_page.hpp"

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
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "review_index.hpp"
#include "review_internal.hpp"

namespace aiaomr::cli {

namespace {

namespace fs = std::filesystem;

using review_detail::build_source_pages;
using review_detail::clamp_item_to_band;
using review_detail::kReviewPageHeightRatio;
using review_detail::ReviewRow;
using review_detail::SourceReview;
using review_detail::translate_review_item;

common::Error relayout_error(std::string message) {
    return common::make_error(common::ErrorCode::kToolError, std::move(message));
}

// 与 plan_review_rows 同公式：system 行矩形 = band ∪ 本系统全部 crop / 签名字形 / 拍号事件框。
common::Rect system_row_rect(const skeleton::SystemLayout& layout,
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

// 一页源页的 items 按 system 分组的下标（保持源页内顺序）；负 system 是页级 items（seam 等）。
struct PageItems {
    std::map<int, std::vector<std::size_t>> by_system;
    std::vector<std::size_t> page_level;
};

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
    int dest_page{0};
    int dest_y{0};
    int rows_in_page{0};
    int page_width{0};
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
        auto written = common::write_review(doc, dir);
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
        // 1) 规划本窗口页上的 systems（按 meta.systems 顺序追加行；翻页公式同 plan_review_rows）。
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
                common::intersect(system_row_rect(layout, window.measures, meta),
                                  common::Rect{0, 0, image.width, image.height});
            if (row_rect.empty()) {
                return fail(relayout_error("review relayout writer: empty row for system " +
                                           std::to_string(layout.index)));
            }
            const int height_cap =
                static_cast<int>(std::lround(page_width * kReviewPageHeightRatio));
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
            first_row_of_source.emplace(layout.page, rows.size());
            row_by_system.emplace(layout.index, rows.size());
            rows.push_back(row);
            dest_y += row_rect.height;
            ++rows_in_page;
            page_width = std::max(page_width, row_rect.width);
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
        std::vector<PageItems> page_items(window_pages);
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
            for (std::size_t item_index = 0; item_index < source.page.items.size(); ++item_index) {
                const int system = source.item_systems[item_index];
                if (system < 0) {
                    page_items[local].page_level.push_back(item_index);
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
                page_items[local].by_system[system].push_back(item_index);
            }
            if (!page_items[local].page_level.empty() &&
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
            const int dx = -row.rect.x;
            const int dy = row.dest_y0 - row.rect.y;
            const SourceReview& source = source_pages[local];
            const PageItems& items = page_items[local];
            if (const auto found = items.by_system.find(row.system);
                found != items.by_system.end()) {
                for (const std::size_t item_index : found->second) {
                    common::ReviewItem item = source.page.items[item_index];
                    translate_review_item(item, dx, dy);
                    open_items.push_back(std::move(item));
                }
            }
            // 页级 items 放在该源页第一行（与 relayout_review_pages 的 first_row_of_source
            // 同口径）。
            const auto first_row = first_row_of_source.find(row.source_page);
            if (first_row != first_row_of_source.end() && first_row->second == ri) {
                for (const std::size_t item_index : items.page_level) {
                    common::ReviewItem item = source.page.items[item_index];
                    if (item.kind == "seam") {
                        clamp_item_to_band(item, row.rect);
                    }
                    translate_review_item(item, dx, dy);
                    open_items.push_back(std::move(item));
                }
            }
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
