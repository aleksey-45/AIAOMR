#include "strip.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <utility>

#include "../internal/image_ops.hpp"
#include "../mask/overlay.hpp"

namespace aiaomr::purify::detail {
namespace {

// 系统条向下/向上带的上下文余量：只供 skeleton 读取 header/向墨扩展区，不参与任何识别
// 判定。3deg 覆盖系统 band 底以下的高谱号带/header cut 下探范围（约 1.3–2.5deg）。
constexpr double kSystemFrameContextDeg = 3.0;

// 系统条上下界：相邻系统 core 为页面级硬边界（与 skeleton neighbor_top/bottom 同源），
// 同时至少覆盖本系统 band，避免 header/号行落在条外。首/末系统扩到页边。
common::Rect system_strip_rect(const PurifiedPage& page, std::size_t index) {
    const std::vector<ScoreSystem>& systems = page.systems;
    const ScoreSystem& system = systems[index];
    int top = 0;
    if (index > 0) {
        top = std::min(systems[index - 1].band.y1(), system.band.y);
    }
    int bottom = page.image.height;
    if (index + 1 < systems.size()) {
        const int support = std::max(
            1, static_cast<int>(std::ceil(std::max(0.0f, system.deg) * kSystemFrameContextDeg)));
        bottom = std::max(systems[index + 1].band.y, system.band.y1() + support);
    }
    top = std::clamp(top, 0, std::max(0, page.image.height - 1));
    bottom = std::clamp(bottom, top + 1, page.image.height);
    return common::Rect{0, top, page.image.width, bottom - top};
}

}  // namespace

std::vector<PurifiedSystem> build_system_records(const PurifiedPage& page) {
    std::vector<PurifiedSystem> records;
    if (page.image.empty() || page.systems.empty()) {
        return records;
    }
    records.reserve(page.systems.size());
    for (std::size_t index = 0; index < page.systems.size(); ++index) {
        const common::Rect rect = system_strip_rect(page, index);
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

}  // namespace aiaomr::purify::detail
