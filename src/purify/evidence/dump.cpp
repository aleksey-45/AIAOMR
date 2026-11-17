#include "dump.hpp"

#include <algorithm>

#include <filesystem>
#include <string>
#include <vector>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "../mask/overlay.hpp"

namespace aiaomr::purify::detail {
namespace {

// 标注上限：UI 掩码连通域最多列 24 个，避免单页 annotations.json 爆掉。
constexpr std::size_t kMaxMaskRegions = 24;
constexpr int kFrameLabelX = 4;
constexpr int kFrameLabelY = 48;
constexpr int kFrameLabelWidth = 48;
constexpr int kFrameLabelHeight = 32;
constexpr std::size_t kMaxSourceIdLabel = 60;

std::string page_number(int index) {
    const int value = std::max(0, index) + 1;
    std::string text = std::to_string(value);
    while (text.size() < 3) {
        text.insert(text.begin(), '0');
    }
    return text;
}

std::vector<common::Rect> mask_regions_limited(const Mask& mask, std::size_t limit) {
    const int page_area = std::max(1, mask.width * mask.height);
    const int min_area = std::max(16, page_area / 20000);
    std::vector<common::Rect> regions = mask_regions(mask, min_area);
    if (regions.size() > limit) {
        regions.resize(limit);
    }
    return regions;
}

void add_frame_label(common::ReviewPage& review, const std::string& source_id,
                     const std::string& fallback) {
    common::ReviewItem item;
    item.kind = "row_label";
    item.bbox = common::Rect{kFrameLabelX, kFrameLabelY, kFrameLabelWidth, kFrameLabelHeight};
    item.color = "#FFFFFF";
    std::string label = source_id.empty() ? fallback : source_id;
    if (label.size() > kMaxSourceIdLabel) {
        label = label.substr(0, kMaxSourceIdLabel - 1) + "...";
    }
    item.label = label;
    review.items.push_back(std::move(item));
}

}  // namespace

void dump_set(const PurifiedSet& set,
              const common::DumpOptions& options) {
    if (set.pages.empty() || options.dir.empty()) {
        return;
    }
    std::error_code create_error;
    std::filesystem::create_directories(options.dir, create_error);
    if (create_error) {
        return;   // review 失败不影响主流程；CLI 负责提示
    }

    common::ReviewDoc doc;
    doc.layer = "purify";
    for (std::size_t position = 0; position < set.pages.size(); ++position) {
        const PurifiedPage& page = set.pages[position];
        if (page.image.empty()) {
            continue;
        }
        const int page_index = page.index >= 0 ? page.index : static_cast<int>(position);
        const std::string base = "page_" + page_number(page_index);
        if (options.images && !page.seams.empty()) {
            (void)common::encode_png(page.image, options.dir / (base + ".stitch.png"));
        }
        common::ReviewPage review;
        review.file = base + ".purified.png";
        review.image = page.image;
        review.footer = "page=" + page_number(page_index) + " layer=purify class=" +
                        std::string(purify_class_name(set.report.cls)) + " source=" +
                        page.source_id + " in=" + std::to_string(set.report.input_frames) +
                        " dropped=" + std::to_string(set.report.dropped_frames);
        // 顺序：掩码填充 -> content 框 -> 接缝 -> 帧标签（与 manual_review_spec 绘制顺序一致）。
        for (const common::Rect& region : mask_regions_limited(page.mask, kMaxMaskRegions)) {
            common::ReviewItem item;
            item.kind = "mask";
            item.bbox = region;
            item.color = "#FF00FF";
            item.label = "ui_mask";
            review.items.push_back(std::move(item));
        }
        common::ReviewItem content;
        content.kind = "content";
        content.bbox = page.content;
        content.color = "#00FF66";
        content.label = "content";
        review.items.push_back(std::move(content));
        for (const int seam : page.seams) {
            common::ReviewItem item;
            item.kind = "seam";
            item.bbox = common::Rect{0, seam, page.image.width, 1};
            item.color = "#FFD400";
            item.label = "seam";
            review.items.push_back(std::move(item));
        }
        add_frame_label(review, page.source_id, base);
        doc.pages.push_back(std::move(review));
    }
    if (doc.pages.empty()) {
        return;
    }
    if (options.json) {
        (void)common::write_review(doc, options.dir);
        return;
    }
    // 只要图不要 JSON：写未标注的 purified.png（不依赖 write_review）。
    if (options.images) {
        for (const common::ReviewPage& review : doc.pages) {
            (void)common::encode_png(review.image, options.dir / review.file);
        }
    }
}

}  // namespace aiaomr::purify::detail
