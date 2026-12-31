#include "aiaomr/measure/training_export.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "../internal.hpp"
#include "tab_digits_internal.hpp"

namespace aiaomr::measure {
namespace {
namespace fs = std::filesystem;

common::Image mask_to_image(const std::vector<uint8_t>& mask, int width, int height) {
    common::Image image;
    image.width = width;
    image.height = height;
    image.channels = 1;
    image.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (std::size_t i = 0; i < image.pixels.size(); ++i) {
        image.pixels[i] = mask[i] != 0 ? static_cast<uint8_t>(255) : static_cast<uint8_t>(0);
    }
    return image;
}

common::Image context_crop(const common::Image& image, const common::Rect& context_rect) {
    common::Image crop = common::crop_region(image, context_rect);
    if (crop.channels == 1 || crop.empty()) {
        return crop;
    }
    common::Image gray;
    gray.width = crop.width;
    gray.height = crop.height;
    gray.channels = 1;
    gray.pixels.resize(static_cast<std::size_t>(crop.width) *
                       static_cast<std::size_t>(crop.height));
    common::gray_pixels(crop, gray.pixels.data());
    return gray;
}

common::Rect context_rect_for(const common::Image& image, const common::Rect& box, double spacing) {
    const int pad_x = std::max(2 * box.width, static_cast<int>(std::lround(2.2 * spacing)));
    const int pad_y = std::max(2 * box.height, static_cast<int>(std::lround(1.2 * spacing)));
    const int x0 = std::max(0, box.x - pad_x);
    const int y0 = std::max(0, box.y - pad_y);
    const int x1 = std::min(image.width, box.x + box.width + pad_x);
    const int y1 = std::min(image.height, box.y + box.height + pad_y);
    return common::Rect{x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0)};
}

} // namespace

Result<int> export_training_tab_candidates(const skeleton::MeasureInput& crop,
                                           const MeasureContext& context,
                                           const ReadOptions& options, int cell_index,
                                           const std::filesystem::path& dir) {
    if (dir.empty()) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "training glyph export dir is empty");
    }
    std::error_code ec;
    fs::create_directories(dir / "glyphs", ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create training export glyphs dir: " +
                                      (dir / "glyphs").string() + " (" + ec.message() + ")");
    }
    fs::create_directories(dir / "cells", ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create training export cells dir: " +
                                      (dir / "cells").string() + " (" + ec.message() + ")");
    }
    fs::create_directories(dir / "contexts", ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create training export contexts dir: " +
                                      (dir / "contexts").string() + " (" + ec.message() + ")");
    }
    fs::create_directories(dir / "gray", ec);
    if (ec) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot create training export gray dir: " +
                                      (dir / "gray").string() + " (" + ec.message() + ")");
    }

    common::Image scratch;
    const common::Image& image = detail::tab_input(crop, scratch);
    detail::TabBand band;
    double spacing = 0.0;
    std::vector<detail::Candidate> all_candidates;
    const char* reason = detail::prepare_tab_candidates(image, crop.tab_lines, options, band,
                                                        spacing, all_candidates);

    std::vector<detail::Candidate> candidates;
    for (detail::Candidate& candidate : all_candidates) {
        if (!candidate.paren) {
            candidates.push_back(std::move(candidate));
        }
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const detail::Candidate& left, const detail::Candidate& right) {
                  const int ll = detail::line_sort_key(left);
                  const int rl = detail::line_sort_key(right);
                  if (ll != rl)
                      return ll < rl;
                  if (left.x != right.x)
                      return left.x < right.x;
                  return left.y < right.y;
              });

    common::Json items = common::Json::array();
    for (std::size_t k = 0; k < candidates.size(); ++k) {
        const detail::Candidate& candidate = candidates[k];
        const std::string file_name =
            "c" + std::to_string(cell_index) + "_g" + std::to_string(k) + ".png";
        const fs::path rel_mask = fs::path("glyphs") / file_name;
        const common::Image mask_image =
            mask_to_image(candidate.mask, candidate.width, candidate.height);
        if (auto written = common::encode_png(mask_image, dir / rel_mask); !written) {
            return common::make_error(
                common::ErrorCode::kToolError,
                "training mask PNG write failed: " + (dir / rel_mask).string() + " (" +
                    written.error().message + ")");
        }
        const common::Rect box{candidate.x, candidate.y, candidate.width, candidate.height};
        const fs::path rel_gray = fs::path("gray") / file_name;
        const common::Image gray_image = context_crop(image, box);
        if (auto written = common::encode_png(gray_image, dir / rel_gray); !written) {
            return common::make_error(
                common::ErrorCode::kToolError,
                "training gray PNG write failed: " + (dir / rel_gray).string() + " (" +
                    written.error().message + ")");
        }
        const common::Rect context_rect = context_rect_for(image, box, spacing);
        const fs::path rel_context = fs::path("contexts") / file_name;
        const common::Image context_image = context_crop(image, context_rect);
        if (auto written = common::encode_png(context_image, dir / rel_context); !written) {
            return common::make_error(
                common::ErrorCode::kToolError,
                "training context PNG write failed: " + (dir / rel_context).string() + " (" +
                    written.error().message + ")");
        }
        items.push_back(common::Json{
            {"candidate_id", "c" + std::to_string(cell_index) + "_g" + std::to_string(k)},
            {"source", "tab"},
            {"source_group", "tab"},
            {"glyph_index", static_cast<int>(k)},
            {"bbox", common::rect_to_json(box)},
            {"width", candidate.width},
            {"height", candidate.height},
            {"tab_line_index", candidate.line},
            {"string", candidate.line >= 0 ? context.strings - candidate.line : 0},
            {"mask_path", rel_mask.generic_string()},
            {"gray_path", rel_gray.generic_string()},
            {"context_path", rel_context.generic_string()},
            {"context_bbox", common::rect_to_json(context_rect)},
            {"context_width", context_rect.width},
            {"context_height", context_rect.height},
        });
    }

    common::Json cell_json{
        {"schema_version", 3},
        {"kind", "tab_glyph_training_export"},
        {"cell_index", cell_index},
        {"coord_space", "tab_input"},
        {"bbox_format", "[x, y, x1, y1]"},
        {"mask_ink_value", 255},
        {"gray_polarity", "ink_dark"},
        {"scan_reason", reason != nullptr ? std::string(reason) : std::string()},
        {"spacing", spacing},
        {"candidate_count", static_cast<int>(candidates.size())},
        {"candidates", std::move(items)},
    };
    const fs::path cell_path = dir / "cells" / ("cell_" + std::to_string(cell_index) + ".json");
    if (auto written = common::write_json_file(cell_path, cell_json, false); !written) {
        return written.error();
    }
    return static_cast<int>(candidates.size());
}

} // namespace aiaomr::measure
