#include "strip.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <span>
#include <string>
#include <utility>

#include "../internal/image_ops.hpp"
#include "../mask/overlay.hpp"

namespace aiaomr::purify::detail {
namespace {

// 系统条向上/向下带的上下文余量：只供 skeleton 读取 header/向墨扩展区，不参与任何识别
// 判定。3deg 覆盖系统 band 底以下的高谱号带/header cut 下探范围（约 1.3–2.5deg）。
constexpr double kSystemFrameContextDeg = 3.0;

} // namespace

// 系统条上下界：相邻系统 core 为页面级硬边界（与 skeleton neighbor_top/bottom 同源），
// 同时至少覆盖本系统 band，避免 header/号行落在条外。首/末系统扩到页边。
common::Rect system_strip_rect(const std::vector<ScoreSystem>& systems, int page_width,
                               int page_height, std::size_t index) {
    const ScoreSystem& system = systems[index];
    const int context = std::max(
        1, static_cast<int>(std::ceil(std::max(0.0f, system.deg) * kSystemFrameContextDeg)));
    // skeleton measure_split 的 3×3 闭运算 ROI 固定外扩 4px（机械上下文，不是判定阈值）；
    // 相邻 band 贴合时仍需要带上 band 上方 4 行（不新增 px 常量，避免扩大 C4 px 豁免预算）。
    const int band_roi_margin = 4;
    int top = 0;
    if (index > 0) {
        top = std::min(systems[index - 1].band.y1(), system.band.y - band_roi_margin);
    }
    int bottom = page_height;
    if (index + 1 < systems.size()) {
        bottom = std::max(systems[index + 1].band.y,
                          system.band.y1() + std::max(band_roi_margin, context));
    }
    top = std::clamp(top, 0, std::max(0, page_height - 1));
    bottom = std::clamp(bottom, top + 1, page_height);
    return common::Rect{0, top, page_width, bottom - top};
}

std::vector<PurifiedSystem> build_system_records(const PurifiedPage& page) {
    std::vector<PurifiedSystem> records;
    if (page.image.empty() || page.systems.empty()) {
        return records;
    }
    records.reserve(page.systems.size());
    for (std::size_t index = 0; index < page.systems.size(); ++index) {
        const common::Rect rect =
            system_strip_rect(page.systems, page.image.width, page.image.height, index);
        PurifiedSystem record;
        record.system = page.systems[index];
        record.frame.image = crop_image(page.image, rect);
        if (!page.mask.empty()) {
            record.frame.mask = crop_mask(page.mask, rect);
        }
        record.frame.page_rect = rect;
        record.frame.page_width = page.image.width;
        record.frame.page_height = page.image.height;
        record.frame.neighbor_top = index > 0 ? page.systems[index - 1].band.y1() : 0;
        record.frame.neighbor_bottom =
            index + 1 < page.systems.size() ? page.systems[index + 1].band.y : page.image.height;
        record.source_frames = page.source_frames;
        records.push_back(std::move(record));
    }
    return records;
}

void rebuild_system_records(PurifiedSet& set) {
    set.systems.clear();
    for (const PurifiedPage& page : set.pages) {
        append_system_records(set, page);
    }
}

void append_system_records(PurifiedSet& set, const PurifiedPage& page) {
    std::vector<PurifiedSystem> records = build_system_records(page);
    set.systems.insert(set.systems.end(), std::make_move_iterator(records.begin()),
                       std::make_move_iterator(records.end()));
}

Result<std::vector<PurifiedPage>> compose_pages_from_systems(const PurifiedSet& set,
                                                             std::span<const int> page_indices,
                                                             bool with_mask) {
    for (std::size_t index = 0; index < page_indices.size(); ++index) {
        if (page_indices[index] < 0 ||
            static_cast<std::size_t>(page_indices[index]) >= set.pages.size()) {
            return common::make_error(common::ErrorCode::kPurifyFailed,
                                      "compose_pages: page index out of range");
        }
        if (index > 0 && page_indices[index] <= page_indices[index - 1]) {
            return common::make_error(common::ErrorCode::kPurifyFailed,
                                      "compose_pages: page_indices must be increasing and unique");
        }
    }
    std::vector<PurifiedPage> pages;
    pages.reserve(page_indices.size());
    for (const int page_index : page_indices) {
        const PurifiedPage& metadata = set.pages[static_cast<std::size_t>(page_index)];
        const int width = metadata.image_width > 0 ? metadata.image_width : metadata.image.width;
        const int height =
            metadata.image_height > 0 ? metadata.image_height : metadata.image.height;
        if (width <= 0 || height <= 0) {
            return common::make_error(common::ErrorCode::kPurifyFailed,
                                      "compose_pages: page has no size metadata");
        }
        if (metadata.systems.empty()) {
            // 零系统页无法从系统条重建：只有保留 fallback 页图时才可投影。
            if (metadata.image.empty()) {
                return common::make_error(common::ErrorCode::kPurifyFailed,
                                          "compose_pages: page has no system frames");
            }
            PurifiedPage fallback = metadata;
            if (!with_mask) {
                fallback.mask = Mask{};
            }
            pages.push_back(std::move(fallback));
            continue;
        }
        // 只拷贝展示投影需要的元数据：整页 mask（dump 时可能有 1 B/px）与页内系统镜像
        // 都不在这里复制；systems 按本页条带重建。
        PurifiedPage page;
        page.index = metadata.index;
        page.source_id = metadata.source_id;
        page.source_frames = metadata.source_frames;
        page.seams = metadata.seams;
        page.restacked = metadata.restacked;
        page.layout = metadata.layout;
        page.system_origins = metadata.system_origins;
        page.image_width = metadata.image_width;
        page.image_height = metadata.image_height;
        page.image.width = width;
        page.image.height = height;
        page.image.channels = 3;
        page.image.pixels.assign(static_cast<std::size_t>(width) * height * 3, 255);
        std::vector<std::pair<int, int>> covered;
        std::vector<const PurifiedSystem*> mask_records;
        for (const PurifiedSystem& record : set.systems) {
            if (record.system.page != page_index) {
                continue;
            }
            page.systems.push_back(record.system);
            const common::Rect& rect = record.frame.page_rect;
            if (rect.x != 0 || rect.width != width || rect.y < 0 || rect.height <= 0 ||
                rect.y + rect.height > height) {
                return common::make_error(common::ErrorCode::kPurifyFailed,
                                          "compose_pages: system frame rect does not cover "
                                          "page width");
            }
            if (record.frame.image.empty() || record.frame.image.width != width ||
                record.frame.image.height != rect.height ||
                record.frame.image.channels != page.image.channels) {
                return common::make_error(common::ErrorCode::kPurifyFailed,
                                          "compose_pages: system frame image size mismatch");
            }
            if (!record.frame.mask.empty() &&
                (record.frame.mask.width != width || record.frame.mask.height != rect.height ||
                 record.frame.mask.bits.size() != static_cast<std::size_t>(width) * rect.height)) {
                return common::make_error(common::ErrorCode::kPurifyFailed,
                                          "compose_pages: system frame mask size mismatch");
            }
            covered.emplace_back(rect.y, rect.y + rect.height);
            for (int y = 0; y < rect.height; ++y) {
                std::copy(record.frame.image.row(y),
                          record.frame.image.row(y) + static_cast<std::size_t>(width) * 3,
                          page.image.row(rect.y + y));
            }
            if (with_mask && !record.frame.mask.empty()) {
                mask_records.push_back(&record);
            }
        }
        if (page.systems.empty()) {
            return common::make_error(common::ErrorCode::kPurifyFailed,
                                      "compose_pages: page has no system frames");
        }
        std::sort(covered.begin(), covered.end());
        int covered_end = 0;
        for (const auto& interval : covered) {
            if (interval.first > covered_end) {
                return common::make_error(common::ErrorCode::kPurifyFailed,
                                          "compose_pages: system frames do not cover page");
            }
            covered_end = std::max(covered_end, interval.second);
        }
        if (covered_end < height) {
            return common::make_error(common::ErrorCode::kPurifyFailed,
                                      "compose_pages: system frames do not cover page");
        }
        if (with_mask && !mask_records.empty()) {
            const bool full_metadata_mask =
                metadata.mask.width == width && metadata.mask.height == height &&
                metadata.mask.bits.size() == static_cast<std::size_t>(width) * height;
            if (full_metadata_mask) {
                // 系统条 mask 是整页 mask 的裁剪；覆盖已验证，直接沿用整页位图（逐字节等价）。
                page.mask = metadata.mask;
            } else {
                page.mask = make_mask(width, height);
            }
            for (const PurifiedSystem* mask_record : mask_records) {
                if (full_metadata_mask) {
                    break;
                }
                const PurifiedSystem& record = *mask_record;
                const int y0 = record.frame.page_rect.y;
                for (int y = 0; y < record.frame.mask.height; ++y) {
                    std::copy(record.frame.mask.bits.data() + record.frame.mask.index(0, y),
                              record.frame.mask.bits.data() + record.frame.mask.index(0, y) + width,
                              page.mask.bits.data() + page.mask.index(0, y0 + y));
                }
            }
        } else if (with_mask && metadata.mask.width == width && metadata.mask.height == height) {
            // 重排页等无条 mask 的页：保留元数据里的“无区域”mask 宽高（bits 空）。
            page.mask.width = width;
            page.mask.height = height;
        }
        pages.push_back(std::move(page));
    }
    return pages;
}

} // namespace aiaomr::purify::detail

namespace aiaomr::purify {

Result<std::vector<PurifiedPage>> compose_pages(const PurifiedSet& set,
                                                std::span<const int> page_indices, bool with_mask) {
    return detail::compose_pages_from_systems(set, page_indices, with_mask);
}

} // namespace aiaomr::purify
