#include "rest_template_match.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

#include "staff_common.hpp"

namespace aiaomr::measure::detail::rest {
namespace {

bool any_dark_near(const cv::Mat& binary, int x, int y) {
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (staff::is_dark(binary, x + dx, y + dy)) {
                return true;
            }
        }
    }
    return false;
}

bool any_template_near(const std::vector<std::vector<uint8_t>>& tmpl, int tx, int ty) {
    const int h = static_cast<int>(tmpl.size());
    const int w = h > 0 ? static_cast<int>(tmpl.front().size()) : 0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int y = ty + dy;
            const int x = tx + dx;
            if (y < 0 || x < 0 || y >= h || x >= w) {
                continue;
            }
            if (tmpl[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] != 0) {
                return true;
            }
        }
    }
    return false;
}

}  // namespace

std::vector<std::vector<uint8_t>> resample_template(const char* const* rows, int base_w,
                                                    int base_h, int width, int height) {
    std::vector<std::vector<uint8_t>> out(static_cast<std::size_t>(height),
                                          std::vector<uint8_t>(static_cast<std::size_t>(width),
                                                               0));
    for (int y = 0; y < height; ++y) {
        const int sy = std::min(base_h - 1, y * base_h / std::max(1, height));
        for (int x = 0; x < width; ++x) {
            const int sx = std::min(base_w - 1, x * base_w / std::max(1, width));
            out[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] =
                rows[sy][sx] == '#' ? 1 : 0;
        }
    }
    return out;
}

// 1px 容差评分：模板来自清晰 GP8 字形，实扫/视频帧的笔画会粗一像素或带模糊晕边。
// 覆盖与精确率都允许 1px 邻域，避免把“同一字形、不同笔画厚度”判成不同形状；
// 结构不同的额外墨迹（如十六分休止的第二钩）仍在容差之外，会被 precision 拒掉。
TemplateScore score_at(const cv::Mat& binary, const std::vector<std::vector<uint8_t>>& tmpl,
                       int x, int y) {
    TemplateScore result;
    const int h = static_cast<int>(tmpl.size());
    const int w = h > 0 ? static_cast<int>(tmpl.front().size()) : 0;
    if (h <= 0 || w <= 0 || x < 0 || y < 0 || x + w > binary.cols || y + h > binary.rows) {
        return result;
    }
    int template_ink = 0;
    int target_ink = 0;
    int covered = 0;
    int explained = 0;
    for (int ty = 0; ty < h; ++ty) {
        for (int tx = 0; tx < w; ++tx) {
            const bool t = tmpl[static_cast<std::size_t>(ty)][static_cast<std::size_t>(tx)] != 0;
            const bool p = staff::is_dark(binary, x + tx, y + ty);
            if (t) {
                ++template_ink;
                if (any_dark_near(binary, x + tx, y + ty)) {
                    ++covered;
                }
            }
            if (p) {
                ++target_ink;
                if (any_template_near(tmpl, tx, ty)) {
                    ++explained;
                }
            }
        }
    }
    if (template_ink == 0) {
        return result;
    }
    result.x = x;
    result.y = y;
    result.w = w;
    result.h = h;
    result.coverage = static_cast<double>(covered) / template_ink;
    result.precision = target_ink == 0 ? 0.0 : static_cast<double>(explained) / target_ink;
    if (result.coverage + result.precision > 0.0) {
        result.score = 2.0 * result.coverage * result.precision /
                       (result.coverage + result.precision);
    }
    return result;
}

bool accepts(const TemplateScore& score) {
    // 容差形状门。实测真字形（含实扫/视频帧）coverage=1.0、precision 0.84–0.97、
    // score 0.91–0.97；十六分休止上钩等同形局部 precision 0.75–0.77、score 0.86–0.87。
    // 因此 precision 与 score 同时设硬门，保留约 0.03 的间隔。
    return score.coverage >= 0.85 && score.precision >= 0.80 && score.score >= 0.88;
}

bool accepts_hook(const TemplateScore& score) {
    // 16/32 的额外钩：同一字形里上面那一钩，precision 被下方钩的墨迹压低
    // （实测 coverage 1.0、precision 0.75–0.77、score 0.86–0.87），单独用更宽的门。
    return score.coverage >= 0.90 && score.precision >= 0.70 && score.score >= 0.80;
}

bool accepts_low_hook(const TemplateScore& score) {
    // 16/32 的最底钩：形状判据仍严格；precision 放宽到 0.72，
    // 因为底钩旁边常紧贴音符/符尾墨迹（实测最差真底钩 coverage 1.0、precision 0.749）。
    // 底钩之后还必须数到额外钩才会输出，所以这里放宽不会单独造成误报。
    return score.coverage >= 0.95 && score.precision >= 0.72 && score.score >= 0.85;
}

std::vector<TemplateScore> scan_line(const cv::Mat& binary,
                                     const std::vector<std::vector<uint8_t>>& tmpl,
                                     int anchor_y, bool center_anchor, bool low_hook) {
    std::vector<TemplateScore> hits;
    if (tmpl.empty() || tmpl.front().empty()) {
        return hits;
    }
    const int h = static_cast<int>(tmpl.size());
    const int w = static_cast<int>(tmpl.front().size());
    const int y = center_anchor ? anchor_y - h / 2 : anchor_y - (h - 1);
    if (y < 0 || y + h > binary.rows) {
        return hits;
    }
    for (int x = 0; x + w <= binary.cols; ++x) {
        const TemplateScore score = score_at(binary, tmpl, x, y);
        if (low_hook ? accepts_low_hook(score) : accepts(score)) {
            hits.push_back(score);
        }
    }
    std::sort(hits.begin(), hits.end(),
              [](const TemplateScore& left, const TemplateScore& right) {
                  return left.score > right.score;
              });
    std::vector<TemplateScore> kept;
    for (const TemplateScore& hit : hits) {
        bool suppressed = false;
        for (const TemplateScore& existing : kept) {
            if (std::abs((hit.x + hit.w / 2) - (existing.x + existing.w / 2)) <
                std::max(4, existing.w / 2)) {
                suppressed = true;
                break;
            }
        }
        if (!suppressed) {
            kept.push_back(hit);
        }
    }
    return kept;
}

}  // namespace aiaomr::measure::detail::rest
