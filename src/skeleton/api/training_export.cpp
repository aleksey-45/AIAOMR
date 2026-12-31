#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "../internal/printed.hpp"
#include "../system/common.hpp"

namespace aiaomr::skeleton::detail {
namespace {
namespace fs = std::filesystem;

struct NontabItem {
    std::string source;
    const char* tag{nullptr};
    common::Rect box;
    int box_index{-1};
    common::Image mask;
};

common::Image band_mask(const InkBand& band, const GlyphComponent& g) {
    common::Image image;
    image.width = g.width;
    image.height = g.height;
    image.channels = 1;
    image.pixels.resize(static_cast<std::size_t>(g.width) * static_cast<std::size_t>(g.height));
    for (int y = 0; y < g.height; ++y) {
        for (int x = 0; x < g.width; ++x) {
            const int lx = g.x + x;
            const int ly = g.y + y;
            const bool is_ink = band.at(lx, ly) != 0 &&
                                (band.erased.empty() ||
                                 band.erased[static_cast<std::size_t>(ly) * band.width + lx] == 0);
            image.pixels[static_cast<std::size_t>(y) * g.width + x] =
                is_ink ? static_cast<uint8_t>(255) : static_cast<uint8_t>(0);
        }
    }
    return image;
}

common::Rect band_rect(const InkBand& band, const GlyphComponent& g) {
    return common::Rect{band.origin_x + g.x, band.origin_y + g.y, g.width, g.height};
}

common::Rect context_rect_for(const Gray& gray, const common::Rect& box, double deg) {
    const int pad_x = std::max(box.width, static_cast<int>(std::lround(2.0 * deg)));
    const int pad_y = std::max(box.height, static_cast<int>(std::lround(1.5 * deg)));
    const int x0 = std::max(0, box.x - pad_x);
    const int y0 = std::max(0, box.y - pad_y);
    const int x1 = std::min(gray.width, box.x + box.width + pad_x);
    const int y1 = std::min(gray.height, box.y + box.height + pad_y);
    return common::Rect{x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0)};
}

common::Image context_crop(const Gray& gray, const common::Rect& rect) {
    common::Image image;
    image.width = rect.width;
    image.height = rect.height;
    image.channels = 1;
    image.pixels.resize(static_cast<std::size_t>(rect.width) *
                        static_cast<std::size_t>(rect.height));
    for (int y = 0; y < rect.height; ++y) {
        for (int x = 0; x < rect.width; ++x) {
            image.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(rect.width) +
                         static_cast<std::size_t>(x)] = gray.at(rect.x + x, rect.y + y);
        }
    }
    return image;
}

int find_box_index(const std::vector<common::Rect>& boxes, const common::Rect& r) {
    const double cx = r.x + r.width / 2.0;
    const double cy = r.y + r.height / 2.0;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        if (cx >= boxes[i].x && cx <= boxes[i].x1() && cy >= boxes[i].y && cy <= boxes[i].y1()) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool overlaps_kept(const common::Rect& r, const std::vector<common::Rect>& kept) {
    const int cx = r.x + r.width / 2;
    const int cy = r.y + r.height / 2;
    for (const common::Rect& k : kept) {
        if (k.contains(cx, cy)) {
            return true;
        }
        const common::Rect inter = common::intersect(r, k);
        if (!inter.empty() && inter.area() * 2 >= std::min(r.area(), k.area())) {
            return true;
        }
    }
    return false;
}

// 五线谱五线带（页面 y 区间；多谱表系统多个带）。小节号、反复次数、三连音数字都印在五条线之外，
// 五线内只会采到谱线/符干/符梁/符头碎片（研究侧曾把 23,760 条这类 tuplet 采样归入
// excluded_nondigit/inside_staff_five_lines）。候选导出直接不产出：bbox 中心落在带内或与带
// 重叠达到自身高度一半即剔除；判断口径与研究侧几何排除一致。
std::vector<std::pair<int, int>> staff_five_line_bands(const SystemCore& system) {
    std::vector<std::pair<int, int>> bands;
    for (const SystemRow& row : system.rows) {
        if (row.kind != RowKind::kStaff || row.lines.empty()) {
            continue;
        }
        const auto [lo, hi] = std::minmax_element(row.lines.begin(), row.lines.end());
        bands.emplace_back(static_cast<int>(std::lround(*lo)), static_cast<int>(std::lround(*hi)));
    }
    if (bands.empty() && system.staff_lines.size() >= 2) {
        const auto [lo, hi] =
            std::minmax_element(system.staff_lines.begin(), system.staff_lines.end());
        bands.emplace_back(static_cast<int>(std::lround(*lo)), static_cast<int>(std::lround(*hi)));
    }
    return bands;
}

bool inside_staff_five_lines(const common::Rect& box,
                             const std::vector<std::pair<int, int>>& bands) {
    const int center_y = box.y + box.height / 2;
    for (const auto& [lo, hi] : bands) {
        if (center_y >= lo && center_y <= hi) {
            return true;
        }
        const int overlap = std::min(box.y + box.height, hi) - std::max(box.y, lo);
        if (overlap > 0 && overlap * 2 >= box.height) {
            return true;
        }
    }
    return false;
}

} // namespace

common::Result<int> export_system_nontab_candidates(
    const Gray& gray, const SystemCore& system, const std::vector<common::Rect>& boxes,
    const std::vector<int>& box_global, const StructureMarks& marks, double cut,
    const SkeletonThresholds& thresholds, int page_index, int system_index,
    int first_box_content_left, const std::filesystem::path& dir) {
    if (dir.empty()) {
        return common::make_error(common::ErrorCode::kToolError, "nontab export dir is empty");
    }
    std::error_code ec;
    fs::create_directories(dir / "nontab_items", ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create nontab_items dir: " + ec.message());
    }
    fs::create_directories(dir / "nontab_masks", ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create nontab_masks dir: " + ec.message());
    }
    fs::create_directories(dir / "contexts", ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create contexts dir: " + ec.message());
    }
    fs::create_directories(dir / "gray", ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create gray dir: " + ec.message());
    }

    std::vector<NontabItem> kept;
    std::vector<common::Rect> kept_boxes;
    const std::vector<std::pair<int, int>> staff_bands = staff_five_line_bands(system);
    auto add_group = [&kept, &kept_boxes, &staff_bands](std::vector<NontabItem>& group) {
        std::sort(group.begin(), group.end(), [](const NontabItem& a, const NontabItem& b) {
            if (a.box.y != b.box.y) {
                return a.box.y < b.box.y;
            }
            return a.box.x < b.box.x;
        });
        for (NontabItem& item : group) {
            // 五线内墨迹不是数字候选（连三连音/小节号都在五线之外）：不产出、也不占去重框。
            if (inside_staff_five_lines(item.box, staff_bands) ||
                overlaps_kept(item.box, kept_boxes)) {
                continue;
            }
            kept_boxes.push_back(item.box);
            kept.push_back(std::move(item));
        }
    };

    // 1. 多小节计数候选（特异粗条门在前，避免计数字被通用号带吸收）（has_multirest_bar
    // 粗条门内宽候选）
    {
        std::vector<NontabItem> group;
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            const int left = i == 0 ? first_box_content_left : 0;
            for (TrainingGlyphSample& s :
                 collect_count_training_glyphs(gray, cut, system, boxes[i], thresholds, left)) {
                group.push_back(NontabItem{"multi_rest_count", "mr", s.box, static_cast<int>(i),
                                           std::move(s.mask)});
            }
        }
        add_group(group);
    }

    // 2. 印刷小节号候选（number_tokens 同源，保留未读出单字）
    {
        std::vector<NontabItem> group;
        for (TrainingGlyphSample& s :
             collect_number_training_glyphs(gray, system, boxes, cut, thresholds)) {
            group.push_back(NontabItem{"printed_measure", "pm", s.box, find_box_index(boxes, s.box),
                                       std::move(s.mask)});
        }
        add_group(group);
    }

    const double deg = system.deg;
    if (!gray.empty() && deg > 0.0 && system.staff_lines.size() >= 2 && !boxes.empty()) {
        // 3. tempo 数字候选：只取已定位 TempoText 数字框（bpm>0）内的连通域组件，不导出 bpm
        {
            std::vector<NontabItem> group;
            for (const TempoText& t : marks.tempo_text) {
                if (t.bpm <= 0 || t.area.empty()) {
                    continue;
                }
                const InkBand band =
                    ink_band(gray, cut, t.area.x, t.area.y, t.area.x1(), t.area.y1());
                for (const GlyphComponent& g : glyph_components(band)) {
                    if (g.width <= 0 || g.height < 0.35 * deg) {
                        continue;
                    }
                    const common::Rect r = band_rect(band, g);
                    group.push_back(
                        NontabItem{"tempo", "tp", r, find_box_index(boxes, r), band_mask(band, g)});
                }
            }
            add_group(group);
        }

        // 4. repeat_ending：与结构记号同源的谱表上方小文字带（4x / 1. 等数字与字母候选）
        {
            const double staff_top = system.staff_lines.front();
            const int scan_x0 = boxes.front().x;
            const int scan_x1 = boxes.back().x1();
            const int text_y0 =
                static_cast<int>(std::lround(staff_top - thresholds.marks.text_band_up_deg * deg));
            const int text_y1 =
                static_cast<int>(std::lround(staff_top - thresholds.marks.text_band_gap_deg * deg));
            const int text_x1 =
                std::min(gray.width, scan_x1 + static_cast<int>(std::lround(3.0 * deg)));
            const InkBand band = ink_band(gray, cut, scan_x0, text_y0, text_x1, text_y1);
            std::vector<NontabItem> group;
            for (const GlyphComponent& g : text_glyphs(band, deg, thresholds)) {
                const common::Rect r = band_rect(band, g);
                group.push_back(NontabItem{"repeat_ending", "re", r, find_box_index(boxes, r),
                                           band_mask(band, g)});
            }
            add_group(group);
        }

        // 5. tuplet 宽邻域候选：只取谱表上方带（三连音数字与小节号一样印在五线之外）。
        // 旧实现还扫「谱表内腔」（staff_top+0.15..+2.2deg）：那里只会采到五线内墨迹，
        // 23,981/25,252 条 tuplet 候选都来自该带；现在由 add_group 的五线内 guard 统一剔除，
        // 不再扫描，避免把整条谱表带的碎片灌进候选池。
        {
            const double staff_top = system.staff_lines.front();
            const int tuplet_y0 = static_cast<int>(std::lround(staff_top - 2.6 * deg));
            const int tuplet_y1 = static_cast<int>(std::lround(staff_top - 0.35 * deg));
            std::vector<NontabItem> group;
            for (std::size_t i = 0; i < boxes.size(); ++i) {
                const InkBand band = ink_band(gray, cut, boxes[i].x, tuplet_y0, boxes[i].x1(),
                                              tuplet_y1, system.staff_lines);
                for (const GlyphComponent& g : glyph_components(band)) {
                    const double h_deg = g.height / deg;
                    const double w_deg = g.width / deg;
                    const double aspect = static_cast<double>(g.width) / std::max(1, g.height);
                    if (h_deg < 0.4 || h_deg > 1.4 || w_deg < 0.18 || w_deg > 1.4 || aspect < 0.2 ||
                        aspect > 2.4) {
                        continue;
                    }
                    if (g.area < 0.015 * deg * deg) {
                        continue;
                    }
                    const common::Rect r = band_rect(band, g);
                    group.push_back(
                        NontabItem{"tuplet", "tu", r, static_cast<int>(i), band_mask(band, g)});
                }
            }
            add_group(group);
        }
    }

    std::sort(kept.begin(), kept.end(), [](const NontabItem& a, const NontabItem& b) {
        if (a.source != b.source) {
            return a.source < b.source;
        }
        if (a.box.y != b.box.y) {
            return a.box.y < b.box.y;
        }
        return a.box.x < b.box.x;
    });

    for (const NontabItem& item : kept) {
        const common::Rect& r = item.box;
        const std::string export_id = std::string(item.tag) + "_p" +
                                      std::to_string(page_index + 1) + "_x" + std::to_string(r.x) +
                                      "_y" + std::to_string(r.y) + "_w" + std::to_string(r.width) +
                                      "_h" + std::to_string(r.height);
        const fs::path rel_mask = fs::path("nontab_masks") / (export_id + ".png");
        if (auto written = common::encode_png(item.mask, dir / rel_mask); !written) {
            return common::make_error(common::ErrorCode::kToolError,
                                      "nontab mask PNG write failed: " + written.error().message);
        }
        const fs::path rel_gray = fs::path("gray") / (export_id + ".png");
        if (auto written = common::encode_png(context_crop(gray, r), dir / rel_gray); !written) {
            return common::make_error(common::ErrorCode::kToolError,
                                      "nontab gray PNG write failed: " +
                                          written.error().message);
        }
        const common::Rect context_rect = context_rect_for(gray, r, deg);
        const fs::path rel_context = fs::path("contexts") / (export_id + ".png");
        if (auto written = common::encode_png(context_crop(gray, context_rect), dir / rel_context);
            !written) {
            return common::make_error(common::ErrorCode::kToolError,
                                      "nontab context PNG write failed: " +
                                          written.error().message);
        }
        const int cell_index =
            (item.box_index >= 0 && item.box_index < static_cast<int>(box_global.size()))
                ? box_global[item.box_index]
                : 0;
        const common::Json j{
            {"schema_version", 3},
            {"kind", "nontab_glyph_training_item"},
            {"export_id", export_id},
            {"source", item.source},
            {"source_group", "non_tab"},
            {"coord_space", "skeleton_virtual_page"},
            {"bbox_format", "[x, y, x1, y1]"},
            {"bbox", common::rect_to_json(r)},
            {"width", r.width},
            {"height", r.height},
            {"page", page_index}, // 与 skeleton.json 的 measures[].page/systems[].page 同为 0 起
            {"system_index", system_index},
            {"cell_index", cell_index},
            {"mask_path", rel_mask.generic_string()},
            {"gray_path", rel_gray.generic_string()},
            {"context_path", rel_context.generic_string()},
            {"context_bbox", common::rect_to_json(context_rect)},
            {"context_width", context_rect.width},
            {"context_height", context_rect.height},
            {"mask_ink_value", 255},
            {"gray_polarity", "ink_dark"},
        };
        if (auto written =
                common::write_json_file(dir / "nontab_items" / (export_id + ".json"), j, false);
            !written) {
            return written.error();
        }
    }
    return static_cast<int>(kept.size());
}

} // namespace aiaomr::skeleton::detail
