#include "cut_plan.hpp"

#include <algorithm>
#include <limits>

namespace aiaomr::purify::detail {
namespace {

// 校验 band/策略；invalid 时返回 false（plan_pages 返回空 vector）。
bool valid_inputs(const std::vector<BandSpan>& bands, const CutPolicy& policy) {
    if (policy.max_page_height <= 0 || policy.band_gap_px < 0) {
        return false;
    }
    for (const BandSpan& band : bands) {
        if (band.height <= 0) {
            return false;
        }
        if (band.height > policy.max_page_height) {
            return false;   // 单 band 本身超高：不可在 band 边界切，调用方回退/降采样
        }
        if (band.y1 < band.y0) {
            return false;
        }
    }
    return true;
}

CutPage make_page(const std::vector<BandSpan>& bands, std::size_t first,
                  std::size_t last, int gap) {
    CutPage page;
    page.first_band = first;
    page.last_band = last;
    long long height = 0;
    for (std::size_t index = first; index <= last; ++index) {
        height += bands[index].height;
        const std::size_t frame = bands[index].source_frame;
        if (page.source_frames.empty() || page.source_frames.back() != frame) {
            page.source_frames.push_back(frame);
        }
    }
    if (last > first) {
        height += static_cast<long long>(gap) * static_cast<long long>(last - first);
    }
    page.height = static_cast<int>(std::min<long long>(
        height, static_cast<long long>(std::numeric_limits<int>::max())));
    return page;
}

}  // namespace

std::vector<CutPage> plan_pages(const std::vector<BandSpan>& bands,
                                const CutPolicy& policy) {
    if (bands.empty()) {
        return {};
    }
    if (!valid_inputs(bands, policy)) {
        return {};
    }
    const bool preserve = policy.ordered_pages && policy.preserve_input_pages &&
                          !policy.legacy_pack_by_height;
    std::vector<CutPage> pages;
    std::size_t page_first = 0;
    long long page_height = 0;
    for (std::size_t index = 0; index < bands.size(); ++index) {
        const BandSpan& band = bands[index];
        const bool frame_boundary =
            preserve && index > page_first &&
            bands[index - 1].source_frame != band.source_frame;
        const long long needed = page_height > 0
                                     ? page_height + policy.band_gap_px + band.height
                                     : band.height;
        const bool height_overflow = needed > policy.max_page_height;
        // 页边界：ordered 输入帧变化；同帧/legacy 累计超过 max 时在 band 边界切页。
        if (frame_boundary || height_overflow) {
            if (index > page_first) {
                pages.push_back(make_page(bands, page_first, index - 1,
                                          policy.band_gap_px));
            }
            page_first = index;
            page_height = band.height;
        } else {
            page_height = needed;
        }
    }
    pages.push_back(make_page(bands, page_first, bands.size() - 1,
                              policy.band_gap_px));
    // 自检不变量：连续覆盖 + 页高≤max（失败则视为 invalid，返回空）。
    std::size_t expected_first = 0;
    for (const CutPage& page : pages) {
        if (page.first_band != expected_first || page.last_band < page.first_band) {
            return {};
        }
        if (page.height > policy.max_page_height) {
            return {};
        }
        expected_first = page.last_band + 1;
    }
    if (expected_first != bands.size()) {
        return {};
    }
    return pages;
}

}  // namespace aiaomr::purify::detail
