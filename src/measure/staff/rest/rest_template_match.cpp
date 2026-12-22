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

struct PreparedTemplate {
    cv::Mat u8; // CV_8U，0/1
    int ink{0};
};

struct PreparedTarget {
    cv::Mat dilated; // CV_8U，0 边界 3x3 膨胀后的 0/1
};

PreparedTemplate prepare_template(const std::vector<std::vector<uint8_t>>& tmpl) {
    PreparedTemplate prepared;
    const int h = static_cast<int>(tmpl.size());
    const int w = h > 0 ? static_cast<int>(tmpl.front().size()) : 0;
    if (h <= 0 || w <= 0) {
        return prepared;
    }
    prepared.u8 = cv::Mat(h, w, CV_8U, cv::Scalar(0));
    for (int ty = 0; ty < h; ++ty) {
        for (int tx = 0; tx < w; ++tx) {
            if (tmpl[static_cast<std::size_t>(ty)][static_cast<std::size_t>(tx)] != 0) {
                prepared.u8.at<uint8_t>(ty, tx) = 1;
                ++prepared.ink;
            }
        }
    }
    return prepared;
}

PreparedTarget prepare_target(const cv::Mat& binary) {
    PreparedTarget target;
    cv::Mat binary01;
    cv::compare(binary, 0, binary01, cv::CMP_GT);
    binary01.convertTo(binary01, CV_8U, 1.0 / 255.0);
    const cv::Mat kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
    cv::dilate(binary01, target.dilated, kernel, cv::Point(-1, -1), 1, cv::BORDER_CONSTANT,
               cv::Scalar(0));
    return target;
}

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
    const PreparedTemplate prepared = prepare_template(tmpl);
    if (prepared.ink <= 0 || band.cols < w || band.rows < h) {
        return hits;
    }
    const PreparedTarget target = prepare_target(band);
    const int out_w = band.cols - w + 1;
    constexpr double kResponseMargin = 1e-4;
    // coverage 上界：模板墨只覆盖 bbox 内的部分位置，因此模板框内膨胀目标墨总和
    // 必不小于任何可过 coverage 门的 covered 值。先用它裁掉不可能产生 hit 的 x。
    cv::Mat dilated_integral;
    cv::integral(target.dilated, dilated_integral, CV_32S);
    const double min_covered = (gate.min_coverage - kResponseMargin) * prepared.ink;
    std::vector<uint8_t> possible_x(static_cast<std::size_t>(out_w), 0);
    bool any_possible = false;
    for (int x = 0; x < out_w; ++x) {
        for (const int dy : {0, -2, 2, -1, 1}) {
            const int candidate_y = y + dy;
            if (candidate_y < 0 || candidate_y + h > binary.rows) {
                continue;
            }
            const int band_y = candidate_y - band_top;
            const int box_sum = dilated_integral.at<int>(band_y + h, x + w) -
                                dilated_integral.at<int>(band_y, x + w) -
                                dilated_integral.at<int>(band_y + h, x) +
                                dilated_integral.at<int>(band_y, x);
            if (static_cast<double>(box_sum) >= min_covered) {
                possible_x[static_cast<std::size_t>(x)] = 1;
                any_possible = true;
                break;
            }
        }
    }
    if (!any_possible) {
        return hits;
    }
    // 只在可能命中的 x 列上计算 coverage 响应；相邻 gap ≤ 模板宽时合并，减少
    // matchTemplate 调用次数，多算的列仍由 possible_x 在探测阶段跳过。
    cv::Mat coverage = cv::Mat::zeros(band.rows - h + 1, out_w, CV_32F);
    int run_start = -1;
    int run_end = -1;
    const auto build_run = [&](int start, int end) {
        const cv::Mat target_slice = target.dilated.colRange(start, end + w);
        cv::Mat run_coverage;
        cv::matchTemplate(target_slice, prepared.u8, run_coverage, cv::TM_CCORR);
        run_coverage.copyTo(coverage(cv::Rect(start, 0, run_coverage.cols, run_coverage.rows)));
    };
    for (int x = 0; x < out_w; ++x) {
        if (possible_x[static_cast<std::size_t>(x)] == 0) {
            continue;
        }
        if (run_start < 0) {
            run_start = x;
            run_end = x;
        } else if (x - run_end - 1 <= w) {
            run_end = x;
        } else {
            build_run(run_start, run_end);
            run_start = x;
            run_end = x;
        }
    }
    build_run(run_start, run_end);
    // precision/score 只在 coverage 通过后由精确 score_at 复算，且只复算粗筛通过的 dy。
    const auto coverage_ok = [&coverage, min_covered](int x, int y) {
        return static_cast<double>(coverage.at<float>(y, x)) >= min_covered;
    };
    for (int x = 0; x < out_w; ++x) {
        if (possible_x[static_cast<std::size_t>(x)] == 0) {
            continue;
        }
        for (const int dy : {0, -2, 2, -1, 1}) {
            const int candidate_y = y + dy;
            if (candidate_y < 0 || candidate_y + h > binary.rows) {
                continue;
            }
            const int band_y = candidate_y - band_top;
            if (!coverage_ok(x, band_y)) {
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
