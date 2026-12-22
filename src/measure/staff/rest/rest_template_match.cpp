#include "../../internal/template_match.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <vector>

#include "../staff_common.hpp"

namespace aiaomr::measure::detail::templ {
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

} // namespace

std::vector<std::vector<uint8_t>> resample_template(const char* const* rows, int base_w, int base_h,
                                                    int width, int height) {
    std::vector<std::vector<uint8_t>> out(static_cast<std::size_t>(height),
                                          std::vector<uint8_t>(static_cast<std::size_t>(width), 0));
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
TemplateScore score_at(const cv::Mat& binary, const std::vector<std::vector<uint8_t>>& tmpl, int x,
                       int y) {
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
        result.score =
            2.0 * result.coverage * result.precision / (result.coverage + result.precision);
    }
    return result;
}

RestResponse build_rest_response(const cv::Mat& binary,
                                 const std::vector<std::vector<uint8_t>>& tmpl) {
    RestResponse response;
    const int h = static_cast<int>(tmpl.size());
    const int w = h > 0 ? static_cast<int>(tmpl.front().size()) : 0;
    if (h <= 0 || w <= 0 || binary.empty() || binary.type() != CV_8U || h > binary.rows ||
        w > binary.cols) {
        return response;
    }
    response.width = w;
    response.height = h;

    // 0/1 图 + 0 边界 3x3 膨胀：any_dark_near / any_template_near 的精确等价。
    cv::Mat binary01;
    cv::compare(binary, 0, binary01, cv::CMP_GT);
    binary01.convertTo(binary01, CV_8U, 1.0 / 255.0);
    cv::Mat binary_f;
    binary01.convertTo(binary_f, CV_32F);

    cv::Mat templ_u8(h, w, CV_8U, cv::Scalar(0));
    int template_ink = 0;
    for (int ty = 0; ty < h; ++ty) {
        for (int tx = 0; tx < w; ++tx) {
            if (tmpl[static_cast<std::size_t>(ty)][static_cast<std::size_t>(tx)] != 0) {
                templ_u8.at<uint8_t>(ty, tx) = 1;
                ++template_ink;
            }
        }
    }
    if (template_ink == 0) {
        return RestResponse{};
    }
    response.template_ink = template_ink;

    const cv::Mat kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
    const auto dilate = [&kernel](const cv::Mat& source) {
        cv::Mat out;
        cv::dilate(source, out, kernel, cv::Point(-1, -1), 1, cv::BORDER_CONSTANT, cv::Scalar(0));
        return out;
    };
    cv::Mat binary_dilated_f;
    dilate(binary01).convertTo(binary_dilated_f, CV_32F);
    cv::Mat templ_f;
    templ_u8.convertTo(templ_f, CV_32F);
    cv::Mat templ_dilated_f;
    dilate(templ_u8).convertTo(templ_dilated_f, CV_32F);

    // TM_CCORR 对 0/1 输入是无权重整数计数，结果与 score_at 的 covered/explained 相同。
    cv::matchTemplate(binary_dilated_f, templ_f, response.coverage, cv::TM_CCORR);
    cv::matchTemplate(binary_f, templ_dilated_f, response.explained, cv::TM_CCORR);
    cv::integral(binary01, response.target_ink, CV_32S);
    return response;
}

TemplateScore RestResponse::score_at(int x, int y) const {
    TemplateScore result;
    if (width <= 0 || height <= 0 || template_ink <= 0 || coverage.empty()) {
        return result;
    }
    if (x < 0 || y < 0 || x >= coverage.cols || y >= coverage.rows) {
        return result;
    }
    const int target = target_ink.at<int>(y + height, x + width) -
                       target_ink.at<int>(y, x + width) - target_ink.at<int>(y + height, x) +
                       target_ink.at<int>(y, x);
    const double covered = coverage.at<float>(y, x);
    const double explained_sum = explained.at<float>(y, x);
    result.x = x;
    result.y = y;
    result.w = width;
    result.h = height;
    result.coverage = covered / template_ink;
    result.precision = target == 0 ? 0.0 : explained_sum / target;
    if (result.coverage + result.precision > 0.0) {
        result.score =
            2.0 * result.coverage * result.precision / (result.coverage + result.precision);
    }
    return result;
}

bool passes(const TemplateScore& score, const ShapeGate& gate) {
    return score.coverage >= gate.min_coverage && score.precision >= gate.min_precision &&
           score.score >= gate.min_score;
}

std::vector<TemplateScore> scan_line(const cv::Mat& binary,
                                     const std::vector<std::vector<uint8_t>>& tmpl, int anchor_y,
                                     bool center_anchor, const ShapeGate& gate) {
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
    // 垂直 band：候选只试 y±2，模板 1px 邻域最多触到 y-3..y+h+2，band 内评分与整图等价；
    // 只在本带 rows 上建 response（省掉 rest 带外的整格 matchTemplate/转换）。
    const int band_top = std::max(0, y - 3);
    const int band_bottom = std::min(binary.rows, y + h + 3);
    const cv::Mat band = binary.rowRange(band_top, band_bottom);
    const RestResponse response = build_rest_response(band, tmpl);
    if (response.template_ink <= 0) {
        return hits;
    }
    // 响应图是 0/1 输入的整数计数和（CV_32F 无损），只用来筛 x/dy；
    // 真正决定 hit 的分数仍用精确 score_at 复算，且只复算粗筛通过的 dy。
    constexpr double kResponseMargin = 1e-4;
    const auto near_gate = [&gate](const TemplateScore& score) {
        return score.coverage >= gate.min_coverage - kResponseMargin &&
               score.precision >= gate.min_precision - kResponseMargin &&
               score.score >= gate.min_score - kResponseMargin;
    };
    for (int x = 0; x + w <= band.cols; ++x) {
        for (const int dy : {0, -2, 2, -1, 1}) {
            const int candidate_y = y + dy;
            if (candidate_y < 0 || candidate_y + h > binary.rows) {
                continue;
            }
            const int band_y = candidate_y - band_top;
            if (!near_gate(response.score_at(x, band_y))) {
                continue;
            }
            TemplateScore score = score_at(band, tmpl, x, band_y);
            if (passes(score, gate)) {
                score.y = candidate_y; // 命中坐标返回整图帧（band 内评分 -> 整图 y）
                hits.push_back(score);
                break;
            }
        }
    }
    std::sort(hits.begin(), hits.end(), [](const TemplateScore& left, const TemplateScore& right) {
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

} // namespace aiaomr::measure::detail::templ
