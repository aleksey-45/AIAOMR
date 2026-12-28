#include "restack.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "../internal/image_ops.hpp"
#include "../page_finalize.hpp"
#include "../warnings.hpp"
#include "strip.hpp"

namespace aiaomr::purify::detail {
namespace {

constexpr uint8_t kBackgroundValue = 255;

// 一条带在重排页上的落位。先算完所有落位（页高、页切分），再一次性分配输出图并搬像素；
// 边搬边扩容会让每页高度依赖分配策略，破坏确定性。
struct Placement {
    std::size_t page{0};   // 源页在输入 span 中的下标
    std::size_t system{0}; // 源页 systems 中的下标
    common::Rect band;     // 已裁到源页内的 band（源页坐标）
    int top{0};            // 在重排页上的 y0
};

struct OutputPage {
    std::vector<Placement> placements;
    int height{0};
};

struct OrderedSystem {
    std::size_t page{0};
    std::size_t system{0};
};

common::Error restack_error(std::string message) {
    return common::make_error(common::ErrorCode::kPurifyFailed, std::move(message));
}

int round_px(double value) {
    return static_cast<int>(std::lround(value));
}

// 空白量只允许非负：负 gap 会让相邻 band 重叠，等于凭空裁掉乐谱内容。
double non_negative(double value) {
    return value > 0.0 ? value : 0.0;
}

std::string page_label(const PurifiedPage& page) {
    return "purify restack: page " + std::to_string(page.index);
}

int page_width_px(const PurifiedPage& page) {
    return page.image_width > 0 ? page.image_width : page.image.width;
}

int page_height_px(const PurifiedPage& page) {
    return page.image_height > 0 ? page.image_height : page.image.height;
}

// 按 (页顺序, band.y0) 收集系统：页顺序取输入 span 顺序（apply 按页下标递增传入），
// 页内再按 band.y0 升序，保证同一页的系统仍按读者顺序堆叠。
Result<std::vector<OrderedSystem>> collect_order(std::span<const PurifiedPage> pages, int& width) {
    std::vector<OrderedSystem> ordered;
    for (std::size_t page_pos = 0; page_pos < pages.size(); ++page_pos) {
        const PurifiedPage& page = pages[page_pos];
        if (page.systems.empty()) {
            continue;
        }
        const int page_width = page_width_px(page);
        const int page_height = page_height_px(page);
        if (page_width <= 0 || page_height <= 0) {
            return restack_error(page_label(page) + " has no page size metadata");
        }
        width = std::max(width, page_width);
        std::vector<std::size_t> order(page.systems.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(), [&page](std::size_t a, std::size_t b) {
            return page.systems[a].band.y < page.systems[b].band.y;
        });
        for (const std::size_t system_pos : order) {
            ordered.push_back(OrderedSystem{page_pos, system_pos});
        }
    }
    return ordered;
}

// 校验一条系统并裁出可搬运的 band；几何坏到无法裁像素时返回错误（不静默丢小节）。
Result<common::Rect> placeable_band(const PurifiedPage& page, const ScoreSystem& system) {
    if (!(system.deg > 0.0f) || !std::isfinite(system.deg)) {
        return restack_error(page_label(page) + " system index " + std::to_string(system.index) +
                             " has non-positive deg");
    }
    if (system.band.empty()) {
        return restack_error(page_label(page) + " system index " + std::to_string(system.index) +
                             " has an empty band");
    }
    const common::Rect page_rect{0, 0, page_width_px(page), page_height_px(page)};
    const common::Rect clipped = common::intersect(system.band, page_rect);
    if (clipped.empty()) {
        return restack_error(page_label(page) + " system index " + std::to_string(system.index) +
                             " band lies outside the page");
    }
    return clipped;
}

// 收尾一页：页高超过 max_side_px 时补一条 restack_band_overflow。单带溢出已单独告警，
// 这里记录实际页高（含上下留白），便于定位“留白参数把页顶爆”的情况。
void finalize_page(OutputPage& page, int height, int width, int max_side,
                   std::vector<OutputPage>& output_pages, std::vector<PurifyWarning>& warnings) {
    page.height = height;
    if (page.height > max_side) {
        add_warning(warnings, "restack_band_overflow",
                    "restacked page " + std::to_string(output_pages.size()) + " height " +
                        std::to_string(page.height) + " px exceeds max_side_px " +
                        std::to_string(max_side) + "; bands kept whole without scaling",
                    common::Rect{0, 0, width, page.height});
    }
    output_pages.push_back(std::move(page));
}

// 按 max_side_px 在两条 band 之间切页，并把每条带落到重排页坐标。
Result<std::vector<OutputPage>> layout_pages(std::span<const PurifiedPage> pages,
                                             const std::vector<OrderedSystem>& ordered,
                                             const RestackParams& params, double gap_deg,
                                             double margin_deg, int width,
                                             std::vector<PurifyWarning>& warnings) {
    const int max_side = params.max_side_px;
    std::vector<OutputPage> output_pages;
    OutputPage current;
    int last_bottom = 0;
    int last_margin = 0;
    bool page_overflow = false;
    for (const OrderedSystem& item : ordered) {
        const PurifiedPage& page = pages[item.page];
        const ScoreSystem& system = page.systems[item.system];
        auto band_result = placeable_band(page, system);
        if (!band_result) {
            return band_result.error();
        }
        const common::Rect band = band_result.value();
        const int gap = round_px(gap_deg * static_cast<double>(system.deg));
        const int margin = round_px(margin_deg * static_cast<double>(system.deg));
        // 单带高于上限、或带高加上下页留白就超上限时，整条保留、不缩放、独占一页：
        // 裁掉半条小节比多占一页更糟；留白也算进来，否则页高会静默越过 max_side_px。
        const bool overflow = band.height > max_side || band.height + 2 * margin > max_side;
        int top = current.placements.empty() ? margin : last_bottom + gap;
        if (!current.placements.empty()) {
            const bool overflowed_page = page_overflow;
            // 已经溢出（或本条自己溢出）的页不能再叠下一条；否则按页尾留白判断换页。
            const bool must_break =
                overflowed_page || overflow || top + band.height + margin > max_side;
            if (must_break) {
                finalize_page(current, last_bottom + last_margin, width, max_side, output_pages,
                              warnings);
                current = OutputPage{};
                page_overflow = false;
                top = margin;
            }
        }
        if (overflow) {
            add_warning(warnings, "restack_band_overflow",
                        page_label(page) + " system index " + std::to_string(system.index) +
                            ": band height " + std::to_string(band.height) + " px plus " +
                            std::to_string(2 * margin) + " px page margins exceeds max_side_px " +
                            std::to_string(max_side) +
                            "; band kept whole on its own page without scaling",
                        system.band);
        }
        current.placements.push_back(Placement{item.page, item.system, band, top});
        last_bottom = top + band.height;
        last_margin = margin;
        page_overflow = page_overflow || overflow;
    }
    if (!current.placements.empty()) {
        finalize_page(current, last_bottom + last_margin, width, max_side, output_pages, warnings);
    }
    return output_pages;
}

// 把一条带拷进重排页，并把 band/core/rows 的坐标平移到新页。
ScoreSystem blit(common::Image& target, std::span<const PurifiedPage> pages,
                 const Placement& place) {
    const ScoreSystem& source = pages[place.page].systems[place.system];
    common::Image crop = crop_image(pages[place.page].image, place.band);
    if (crop.channels != 3) {
        crop = to_rgb(crop); // 重排页契约是 RGB 8-bit
    }
    for (int y = 0; y < crop.height; ++y) {
        const uint8_t* src = crop.row(y);
        uint8_t* dst = target.pixel(place.band.x, place.top + y);
        std::copy(src, src + crop.stride(), dst);
    }
    ScoreSystem translated = source;
    // band/core/rows 统一走 page_finalize 的 translate_system（与裁白边同一份平移）；
    // 落位 band 可能被页界裁剪过，最后按落位矩形回写。
    translate_system(translated, place.band.x - source.band.x, place.top - source.band.y);
    translated.band = common::Rect{place.band.x, place.top, place.band.width, place.band.height};
    return translated;
}

} // namespace

namespace {

// 先布局、后搬像素的共用实现：layout_pages 的校验/告警先全部跑完（坏带在任何像素搬运前
// 返回错误），再按输出页顺序搬像素。release(page_pos) 在某源页最后一条 band 搬完后调用；
// sink 按输出页顺序接管每张重排页。两条公开入口只在这两个回调上不同，保证逐字节一致。
template <typename Sink, typename Release>
Result<void> restack_each_impl(std::span<const PurifiedPage> pages, const RestackParams& params,
                               std::vector<PurifyWarning>& warnings, Sink&& sink,
                               Release&& release) {
    if (pages.empty()) {
        return {};
    }
    if (params.max_side_px <= 0) {
        return restack_error("purify restack: max_side_px must be positive");
    }
    const double gap_deg = non_negative(params.gap_deg);
    const double margin_deg = non_negative(params.margin_deg);

    int width = 0;
    auto ordered = collect_order(pages, width);
    if (!ordered) {
        return ordered.error();
    }
    if (ordered.value().empty()) {
        return {};
    }
    auto laid_out =
        layout_pages(pages, ordered.value(), params, gap_deg, margin_deg, width, warnings);
    if (!laid_out) {
        return laid_out.error();
    }
    const std::vector<OutputPage> output_pages = laid_out.take();

    // 每条源页还剩多少条 band 没搬；归零后该源页不再被任何落位引用，可立即释放。
    std::vector<std::size_t> remaining(pages.size(), 0);
    for (const OutputPage& out_page : output_pages) {
        for (const Placement& place : out_page.placements) {
            ++remaining[place.page];
        }
    }
    for (const OutputPage& out_page : output_pages) {
        RestackedPage restacked;
        restacked.image.width = width;
        restacked.image.height = out_page.height;
        restacked.image.channels = 3;
        restacked.image.pixels.assign(restacked.image.byte_size(), kBackgroundValue);
        restacked.systems.reserve(out_page.placements.size());
        for (const Placement& place : out_page.placements) {
            restacked.systems.push_back(blit(restacked.image, pages, place));
            if (--remaining[place.page] == 0) {
                release(place.page);
            }
        }
        sink(std::move(restacked));
    }
    return {};
}

} // namespace

Result<std::vector<RestackedPage>> restack_systems(std::span<const PurifiedPage> pages,
                                                   const RestackParams& params,
                                                   std::vector<PurifyWarning>& warnings) {
    std::vector<RestackedPage> result;
    auto built = restack_each_impl(
        pages, params, warnings,
        [&result](RestackedPage&& page) { result.push_back(std::move(page)); }, [](std::size_t) {});
    if (!built) {
        return built.error();
    }
    return result;
}

Result<void> restack_systems_each(std::span<PurifiedPage> pages, const RestackParams& params,
                                  std::vector<PurifyWarning>& warnings,
                                  const std::function<void(RestackedPage&&)>& sink) {
    return restack_each_impl(
        std::span<const PurifiedPage>(pages), params, warnings,
        [&sink](RestackedPage&& page) { sink(std::move(page)); },
        [pages](std::size_t page_pos) {
            // 只清像素/掩码；source_id、systems 等元数据留给重排页的 source_id / 编号读取。
            pages[page_pos].image = common::Image{};
            pages[page_pos].mask = Mask{};
        });
}

namespace {

void translate_row_crops(ScoreSystem& system, int dx, int dy) {
    for (RowLine& row : system.rows) {
        if (row.crop.has_value()) {
            row.crop->box.x += dx;
            row.crop->box.y += dy;
        }
    }
    for (int& barline : system.shared_barlines) {
        barline += dx;
    }
}

std::string restacked_source_id(const std::vector<PurifiedPage>& pages,
                                const std::vector<ScoreSystem>& systems) {
    std::vector<int> source_pages;
    for (const ScoreSystem& system : systems) {
        if (std::find(source_pages.begin(), source_pages.end(), system.source_page) ==
            source_pages.end()) {
            source_pages.push_back(system.source_page);
        }
    }
    std::string joined;
    for (const int source_page : source_pages) {
        if (source_page < 0 || static_cast<std::size_t>(source_page) >= pages.size()) {
            continue;
        }
        if (!joined.empty()) {
            joined += "+";
        }
        joined += pages[static_cast<std::size_t>(source_page)].source_id;
    }
    if (joined.empty()) {
        joined = "restacked";
    }
    return joined;
}

} // namespace

Result<void> restack_system_records(PurifiedSet& set, const common::RowPlan& plan,
                                    const PurifyOptions& options,
                                    std::vector<PurifyWarning>& warnings) {
    if (set.pages.empty() || set.systems.empty()) {
        return {};
    }
    RestackParams params;
    params.gap_deg = options.restack_gap_deg;
    params.margin_deg = options.system_margin_deg;
    params.max_side_px = effective_page_max_side(options);
    if (params.max_side_px <= 0) {
        return restack_error("purify restack: max_side_px must be positive");
    }
    int width = 0;
    auto ordered = collect_order(set.pages, width);
    if (!ordered) {
        return ordered.error();
    }
    if (ordered.value().empty()) {
        return {};
    }
    auto laid_out = layout_pages(set.pages, ordered.value(), params,
                                 non_negative(params.gap_deg), non_negative(params.margin_deg),
                                 width, warnings);
    if (!laid_out) {
        return laid_out.error();
    }
    const std::vector<OutputPage> output_pages = laid_out.take();
    // set.systems 是页内 systems 展平：建立 (page, system_pos) -> strip 下标映射。
    std::vector<std::vector<std::size_t>> strip_index(set.pages.size());
    std::size_t cursor = 0;
    for (std::size_t page_pos = 0; page_pos < set.pages.size(); ++page_pos) {
        strip_index[page_pos].reserve(set.pages[page_pos].systems.size());
        for (std::size_t system_pos = 0; system_pos < set.pages[page_pos].systems.size();
             ++system_pos) {
            if (cursor >= set.systems.size()) {
                return restack_error("purify restack: systems do not match pages");
            }
            strip_index[page_pos].push_back(cursor++);
        }
    }
    if (cursor != set.systems.size()) {
        return restack_error("purify restack: systems do not match pages");
    }
    std::vector<PurifiedSystem> source = std::move(set.systems);
    std::vector<PurifiedPage> new_pages;
    std::vector<PurifiedSystem> new_systems;
    new_pages.reserve(output_pages.size());
    int next_index = 1;
    for (const OutputPage& out_page : output_pages) {
        PurifiedPage page;
        page.index = static_cast<int>(new_pages.size());
        page.restacked = true;
        page.layout = common::legacy_rows(plan);
        page.image_width = width;
        page.image_height = out_page.height;
        if (options.keep_page_mask) {
            page.mask.width = width;
            page.mask.height = out_page.height;
        }
        struct SourceRef {
            std::size_t strip{0};
            common::Rect src_band;
            common::Rect dest_band;
        };
        std::vector<SourceRef> refs;
        refs.reserve(out_page.placements.size());
        page.systems.reserve(out_page.placements.size());
        for (const Placement& place : out_page.placements) {
            const std::size_t src_index = strip_index[place.page][place.system];
            const ScoreSystem& source_system = source[src_index].system;
            const int dx = place.band.x - source_system.band.x;
            const int dy = place.top - source_system.band.y;
            ScoreSystem translated = source_system;
            translate_system(translated, dx, dy);
            translate_row_crops(translated, dx, dy);
            translated.index = next_index++;
            translated.page = page.index;
            translated.band =
                common::Rect{place.band.x, place.top, place.band.width, place.band.height};
            page.systems.push_back(translated);
            refs.push_back(SourceRef{src_index, place.band, translated.band});
        }
        page.source_id = restacked_source_id(set.pages, page.systems);
        for (std::size_t system_pos = 0; system_pos < page.systems.size(); ++system_pos) {
            const common::Rect rect =
                system_strip_rect(page.systems, width, out_page.height, system_pos);
            common::Image strip;
            strip.width = width;
            strip.height = rect.height;
            strip.channels = 3;
            strip.pixels.assign(static_cast<std::size_t>(width) * rect.height * 3, 255);
            // 重排页 = 白底 + 各 band；条是该页在 page_rect 内的像素，故复制所有相交 band。
            for (std::size_t band_pos = 0; band_pos < refs.size(); ++band_pos) {
                const SourceRef& ref = refs[band_pos];
                const common::Rect& dest_band = ref.dest_band;
                const int y0 = std::max(dest_band.y, rect.y);
                const int y1 = std::min(dest_band.y1(), rect.y1());
                if (y0 >= y1) {
                    continue;
                }
                const PurifiedSystem& src = source[ref.strip];
                const common::Image& src_image = src.frame.image;
                const common::Rect& src_rect = src.frame.page_rect;
                if (src_image.empty() || src_image.channels != 3 ||
                    src_image.width != src_rect.width ||
                    src_image.height != src_rect.height || ref.src_band.x < src_rect.x ||
                    ref.src_band.x1() > src_rect.x1() || ref.src_band.y < src_rect.y ||
                    ref.src_band.y1() > src_rect.y1()) {
                    return restack_error("purify restack: source system strip does not cover "
                                         "its band");
                }
                const int copy_width = ref.src_band.width;
                for (int y = y0; y < y1; ++y) {
                    const int src_y = ref.src_band.y + (y - dest_band.y);
                    const uint8_t* src_row =
                        src_image.row(src_y - src_rect.y) +
                        static_cast<std::size_t>(ref.src_band.x - src_rect.x) * 3;
                    uint8_t* dst_row = strip.row(y - rect.y) +
                                       static_cast<std::size_t>(dest_band.x) * 3;
                    std::copy(src_row, src_row + static_cast<std::size_t>(copy_width) * 3,
                              dst_row);
                }
            }
            PurifiedSystem record;
            record.system = page.systems[system_pos];
            record.frame.image = std::move(strip);
            record.frame.page_rect = rect;
            record.frame.page_width = width;
            record.frame.page_height = out_page.height;
            record.frame.neighbor_top =
                system_pos > 0 ? page.systems[system_pos - 1].band.y1() : 0;
            record.frame.neighbor_bottom = system_pos + 1 < page.systems.size()
                                               ? page.systems[system_pos + 1].band.y
                                               : out_page.height;
            new_systems.push_back(std::move(record));
        }
        new_pages.push_back(std::move(page));
    }
    set.pages = std::move(new_pages);
    set.systems = std::move(new_systems);
    return {};
}

} // namespace aiaomr::purify::detail
