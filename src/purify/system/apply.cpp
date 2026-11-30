#include "apply.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "../crop/content_box.hpp"
#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "../mask/overlay.hpp"
#include "../warnings.hpp"
#include "layout.hpp"
#include "restack.hpp"

namespace aiaomr::purify::detail {
namespace {

// 与 evidence/dump 的 page_XXX 编号一致（1 起、3 位补零），保证 original.png 同目录同名族。
constexpr int kPageLabelWidth = 3;

std::string page_label(int index) {
    std::string text = std::to_string(std::max(0, index) + 1);
    while (static_cast<int>(text.size()) < kPageLabelWidth) {
        text.insert(text.begin(), '0');
    }
    return text;
}

SystemLayoutParams layout_params(const PurifyOptions& options) {
    SystemLayoutParams params;
    // 拼接页上的短带可能是被页边或帧边切掉的真系统：按 clipped_* 标记保留，
    // 不能沿用 V 拼接时的“半系统”过滤（那会把整条小节丢掉）。
    params.detect.drop_half_bands = false;
    params.system_margin_deg = options.system_margin_deg;
    params.mark_margin_deg = options.mark_margin_deg;
    return params;
}

int vertical_overlap(const common::Rect& a, const common::Rect& b) {
    const int y0 = std::max(a.y, b.y);
    const int y1 = std::min(a.y1(), b.y1());
    return std::max(0, y1 - y0);
}

// 把 stitch 阶段的跨帧合并证据挂到命中它的系统上：按纵向重叠最大的一条 origin，
// 且重叠不少于较短一边的一半，避免把相邻系统的证据串错。
void attach_merge_evidence(PurifiedPage& page) {
    if (page.system_origins.empty()) {
        return;
    }
    for (ScoreSystem& system : page.systems) {
        const SystemOrigin* best = nullptr;
        int best_overlap = 0;
        for (const SystemOrigin& origin : page.system_origins) {
            const int overlap = vertical_overlap(system.band, origin.band);
            if (overlap > best_overlap) {
                best_overlap = overlap;
                best = &origin;
            }
        }
        if (best == nullptr) {
            continue;
        }
        const int shorter = std::min(system.band.height, best->band.height);
        if (best_overlap * 2 < shorter) {
            continue;
        }
        system.merged_from = best->merged_from;
        system.merge_confidence = best->merge_confidence;
    }
}

void detect_page_systems(PurifiedPage& page, std::span<const common::RowKind> declared,
                         const SystemLayoutParams& params, int& next_index,
                         std::vector<PurifyWarning>& warnings) {
    page.layout.assign(declared.begin(), declared.end());
    page.systems = build_systems(to_gray(page.image), declared, params, warnings);
    attach_merge_evidence(page);
    for (ScoreSystem& system : page.systems) {
        system.index = next_index++;
        system.page = page.index;
        system.source_page = page.index;   // 重排前的来源页，重排后保持不变
    }
}

// 重排前原页只在 dump/review 时需要；写盘后即丢弃，不常驻 PurifiedSet。
void write_original_pages(const PurifiedSet& set, const PurifyOptions& options) {
    if (options.original_png_dir.empty()) {
        return;
    }
    std::error_code create_error;
    std::filesystem::create_directories(options.original_png_dir, create_error);
    if (create_error) {
        return;
    }
    const std::filesystem::path dir(options.original_png_dir);
    for (const PurifiedPage& page : set.pages) {
        if (page.image.empty()) {
            continue;
        }
        const std::string name = "page_" + page_label(page.index) + ".original.png";
        if (auto written = common::encode_png(page.image, dir / name); !written) {
            std::fprintf(stderr, "aiaomr: purify: original page write failed: %s\n",
                         written.error().message.c_str());
        }
    }
}

std::string restacked_source_id(const PurifiedSet& original,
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
        if (source_page < 0 || static_cast<std::size_t>(source_page) >= original.pages.size()) {
            continue;
        }
        if (!joined.empty()) {
            joined += "+";
        }
        joined += original.pages[static_cast<std::size_t>(source_page)].source_id;
    }
    if (joined.empty()) {
        joined = "restacked";
    }
    return joined;
}

std::vector<PurifiedPage> build_restacked_pages(const PurifiedSet& original,
                                                std::vector<RestackedPage> restacked,
                                                std::span<const common::RowKind> declared,
                                                const PurifyOptions& options,
                                                std::vector<PurifyWarning>& warnings) {
    std::vector<PurifiedPage> pages;
    pages.reserve(restacked.size());
    for (RestackedPage& source : restacked) {
        PurifiedPage page;
        page.image = std::move(source.image);
        if (page.image.empty()) {
            continue;
        }
        page.index = static_cast<int>(pages.size());
        if (options.keep_page_mask) {
            page.mask = make_mask(page.image.width, page.image.height);
        }
        page.systems = std::move(source.systems);
        page.restacked = true;
        page.layout.assign(declared.begin(), declared.end());
        page.source_id = restacked_source_id(original, page.systems);
        if (const auto found = find_content_box(page.image, options.content_margin); found) {
            page.content = found.value();
        } else {
            add_warning(warnings, "content_not_found",
                        "restacked page " + page_label(page.index) +
                            " has no detectable content; whole page kept",
                        std::nullopt);
            page.content = common::Rect{0, 0, page.image.width, page.image.height};
        }
        pages.push_back(std::move(page));
    }
    return pages;
}

void number_restacked_systems(std::vector<PurifiedPage>& pages) {
    int next_index = 1;
    for (PurifiedPage& page : pages) {
        for (ScoreSystem& system : page.systems) {
            system.index = next_index++;
            system.page = page.index;
        }
    }
}

}  // namespace

Result<void> apply_system_layout(PurifiedSet& set, std::span<const common::RowKind> declared,
                                 const PurifyOptions& options) {
    if (!options.detect_systems || set.pages.empty()) {
        return {};
    }
    std::vector<PurifyWarning> warnings;
    const SystemLayoutParams params = layout_params(options);
    std::size_t total_systems = 0;
    int next_index = 1;
    for (PurifiedPage& page : set.pages) {
        detect_page_systems(page, declared, params, next_index, warnings);
        total_systems += page.systems.size();
    }
    if (options.restack && total_systems > 0) {
        write_original_pages(set, options);
        RestackParams restack_params;
        restack_params.gap_deg = options.restack_gap_deg;
        restack_params.margin_deg = options.system_margin_deg;
        restack_params.max_side_px = effective_max_side(options.max_side_px);
        auto restacked = restack_systems(set.pages, restack_params, warnings);
        if (!restacked) {
            append_warnings(set.report.warnings, warnings);
            return restacked.error();
        }
        std::vector<PurifiedPage> pages =
            build_restacked_pages(set, restacked.take(), declared, options, warnings);
        if (!pages.empty()) {
            number_restacked_systems(pages);
            set.pages = std::move(pages);
        }
    }
    append_warnings(set.report.warnings, warnings);
    return {};
}

Result<void> apply_system_layout_to_page(PurifiedPage& page,
                                         std::span<const common::RowKind> declared,
                                         const PurifyOptions& options, int first_index,
                                         std::vector<PurifyWarning>& warnings) {
    if (!options.detect_systems) {
        return {};
    }
    if (options.restack) {
        return common::make_error(
            common::ErrorCode::kPurifyFailed,
            "purify_append: restack needs all pages at once; use the batch purify() entry for V/S");
    }
    detect_page_systems(page, declared, layout_params(options), first_index, warnings);
    return {};
}

}  // namespace aiaomr::purify::detail
