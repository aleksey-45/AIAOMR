#include "../../internal/printed.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <vector>

#include "chain.hpp"
#include "internal.hpp"

namespace aiaomr::skeleton::detail {
namespace {

common::Image mask_image(const cv::Mat& mat) {
    common::Image image;
    image.width = mat.cols;
    image.height = mat.rows;
    image.channels = 1;
    image.pixels.resize(static_cast<std::size_t>(mat.cols) * static_cast<std::size_t>(mat.rows));
    for (int y = 0; y < mat.rows; ++y) {
        const uchar* src = mat.ptr<uchar>(y);
        uint8_t* dst = image.row(y);
        for (int x = 0; x < mat.cols; ++x) {
            dst[x] = src[x] != 0 ? static_cast<uint8_t>(255) : static_cast<uint8_t>(0);
        }
    }
    return image;
}

void sort_samples(std::vector<TrainingGlyphSample>& out) {
    std::sort(out.begin(), out.end(),
              [](const TrainingGlyphSample& a, const TrainingGlyphSample& b) {
                  if (a.box.y != b.box.y) {
                      return a.box.y < b.box.y;
                  }
                  return a.box.x < b.box.x;
              });
}

} // namespace

std::vector<TrainingGlyphSample>
collect_number_training_glyphs(const Gray& gray, const SystemCore& system,
                               const std::vector<common::Rect>& boxes, double cut,
                               const SkeletonThresholds& thresholds) {
    std::vector<TrainingGlyphSample> out;
    if (gray.empty() || boxes.empty() || system.staff_lines.empty()) {
        return out;
    }
    // 与 read_printed_numbers 主路同源：number_tokens 内部已按字高/长宽比/面积筛出候选，
    // 且保留未读出 token 的 glyphs（不只看 token.value）。
    // 只有候选导出打开 split_wide（大号粘连数字拆成单字候选）；读数路径不拆，行为不变。
    const std::vector<printed::Token> tokens =
        printed::number_tokens(gray, cut, system, boxes, thresholds, true);
    std::set<std::array<int, 4>> seen;
    for (const printed::Token& token : tokens) {
        for (const printed::Glyph& glyph : token.glyphs) {
            const std::array<int, 4> key = {glyph.rect.x, glyph.rect.y, glyph.rect.width,
                                            glyph.rect.height};
            if (!seen.insert(key).second) {
                continue;
            }
            out.push_back(TrainingGlyphSample{glyph.rect, mask_image(glyph.mask)});
        }
    }
    sort_samples(out);
    return out;
}

std::vector<TrainingGlyphSample> collect_count_training_glyphs(const Gray& gray, double cut,
                                                               const SystemCore& system,
                                                               const common::Rect& box,
                                                               const SkeletonThresholds& thresholds,
                                                               int content_left) {
    std::vector<TrainingGlyphSample> out;
    if (gray.empty() || system.staff_lines.size() < 2 || box.empty()) {
        return out;
    }
    // 保留生产粗条几何闸，避免把普通音符符干当计数；内部字高/宽用宽候选带（非判定标签）。
    if (!printed::has_multirest_bar(gray, cut, system, box, thresholds, content_left)) {
        return out;
    }
    const SkeletonThresholds::Count& c = thresholds.count;
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const int y0 = static_cast<int>(std::lround(staff_top - c.band_up_deg * deg));
    const int y1 = static_cast<int>(std::lround(staff_top - c.band_bottom_deg * deg));
    const std::vector<printed::Glyph> glyphs =
        printed::component_glyphs(gray, cut, y0, y1, box.x, box.x1(), system.staff_lines);
    for (const printed::Glyph& glyph : glyphs) {
        const double h_deg = glyph.rect.height / deg;
        const double w_deg = glyph.rect.width / deg;
        if (h_deg < 0.8 || h_deg > 4.5 || w_deg < 0.25 || w_deg > 4.5) {
            continue;
        }
        out.push_back(TrainingGlyphSample{glyph.rect, mask_image(glyph.mask)});
    }
    sort_samples(out);
    return out;
}

} // namespace aiaomr::skeleton::detail
