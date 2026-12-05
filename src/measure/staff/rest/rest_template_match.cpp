#include "rest_template_match.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <vector>

#include "../staff_common.hpp"

namespace aiaomr::measure::detail::rest {
namespace {

// 休止救援 WZNCC 门（真实分数校准见 docs/spec/measure_spec.md）；初值取高门，校准后调低。
constexpr double kRestRescueWzMin = 0.82;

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

// 休止模板的 WZNCC 预生成：T=模板墨 0/1；W=墨 1.0、1px 过渡 0.6、3px 外环软带 0.2。
// 与符头共用思路：附着谱线/符干/beam 的墨迹落在过渡/软带，不会主导分数；外圈被填满
// （黑块/梁端）仍有 0.2 权重惩罚。谱线整行全黑时在复核内再降权到 0.25。
struct RestTemplateMasks {
    cv::Mat templ;  // CV_32F 0/1
    cv::Mat weight; // CV_32F
};

RestTemplateMasks build_rest_masks(const std::vector<std::vector<uint8_t>>& tmpl) {
    RestTemplateMasks masks;
    const int h = static_cast<int>(tmpl.size());
    const int w = h > 0 ? static_cast<int>(tmpl.front().size()) : 0;
    if (h <= 0 || w <= 0) {
        return masks;
    }
    masks.templ = cv::Mat::zeros(h, w, CV_32F);
    masks.weight = cv::Mat::zeros(h, w, CV_32F);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (tmpl[static_cast<std::size_t>(y)][static_cast<std::size_t>(x)] == 0) {
                continue;
            }
            masks.templ.at<float>(y, x) = 1.0f;
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    const int ty = y + dy;
                    const int tx = x + dx;
                    if (ty < 0 || tx < 0 || ty >= h || tx >= w) {
                        continue;
                    }
                    const int distance = std::max(std::abs(dx), std::abs(dy));
                    const float value = distance == 0 ? 1.0f : (distance <= 1 ? 0.6f : 0.2f);
                    float& slot = masks.weight.at<float>(ty, tx);
                    slot = std::max(slot, value);
                }
            }
        }
    }
    return masks;
}

double rest_weighted_zncc(const cv::Mat& binary, const RestTemplateMasks& masks, int x, int y) {
    const int h = masks.templ.rows;
    const int w = masks.templ.cols;
    if (h <= 0 || w <= 0 || x < 0 || y < 0 || x + w > binary.cols || y + h > binary.rows) {
        return 0.0;
    }
    double sum_w = 0.0;
    double sum_i = 0.0;
    double sum_t = 0.0;
    for (int ty = 0; ty < h; ++ty) {
        const uint8_t* row = binary.ptr<uint8_t>(y + ty);
        const float* weight_row = masks.weight.ptr<float>(ty);
        const float* templ_row = masks.templ.ptr<float>(ty);
        int dark_count = 0;
        for (int tx = 0; tx < w; ++tx) {
            if (row[x + tx] != 0) {
                ++dark_count;
            }
        }
        const double row_factor = dark_count == w ? 0.25 : 1.0;
        for (int tx = 0; tx < w; ++tx) {
            const double vw = weight_row[tx] * row_factor;
            if (vw <= 1e-4) {
                continue;
            }
            sum_w += vw;
            sum_i += vw * (row[x + tx] != 0 ? 1.0 : 0.0);
            sum_t += vw * templ_row[tx];
        }
    }
    if (sum_w <= 1e-6) {
        return 0.0;
    }
    const double mean_i = sum_i / sum_w;
    const double mean_t = sum_t / sum_w;
    double cov = 0.0;
    double var_i = 0.0;
    double var_t = 0.0;
    for (int ty = 0; ty < h; ++ty) {
        const uint8_t* row = binary.ptr<uint8_t>(y + ty);
        const float* weight_row = masks.weight.ptr<float>(ty);
        const float* templ_row = masks.templ.ptr<float>(ty);
        int dark_count = 0;
        for (int tx = 0; tx < w; ++tx) {
            if (row[x + tx] != 0) {
                ++dark_count;
            }
        }
        const double row_factor = dark_count == w ? 0.25 : 1.0;
        for (int tx = 0; tx < w; ++tx) {
            const double vw = weight_row[tx] * row_factor;
            if (vw <= 1e-4) {
                continue;
            }
            const double di = (row[x + tx] != 0 ? 1.0 : 0.0) - mean_i;
            const double dt = templ_row[tx] - mean_t;
            cov += vw * di * dt;
            var_i += vw * di * di;
            var_t += vw * dt * dt;
        }
    }
    const double denominator = std::sqrt(var_i * var_t);
    return denominator > 1e-12 ? cov / denominator : 0.0;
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

bool accepts(const TemplateScore& score) {
    // 容差形状门。实测真字形（含实扫/视频帧）coverage=1.0、precision 0.84–0.97、
    // score 0.91–0.97；十六分休止上钩等同形局部 precision 0.75–0.77、score 0.86–0.87。
    // 视频帧降采样后真字形 precision 可低至 0.78、score 仍 >= 0.88；因此 precision
    // 设 0.78，与同形上钩的 0.77 留 0.01 间隔，score 独立卡 0.88 防误收。
    return score.coverage >= 0.85 && score.precision >= 0.78 && score.score >= 0.88;
}

bool accepts_hook(const TemplateScore& score) {
    // 16/32 的额外钩：同一字形里上面那一钩，precision 被下方钩的墨迹压低
    // （清晰排版实测 coverage 1.0、precision 0.75–0.77、score 0.86–0.87），单独用更宽的门。
    // 视频帧降采样后笔画变粗，真上钩 precision 可低到 0.67–0.70（V/da_shi 20 处，coverage
    // 仍为 1.0），故门取 0.66；八分模板误配十六分上钩的同形误差在 0.75 以上，不会误收。
    return score.coverage >= 0.90 && score.precision >= 0.66 && score.score >= 0.80;
}

bool accepts_low_hook(const TemplateScore& score) {
    // 16/32 的最底钩：形状判据仍严格；precision 放宽到 0.72，
    // 因为底钩旁边常紧贴音符/符尾墨迹（实测最差真底钩 coverage 1.0、precision 0.749）。
    // 底钩之后还必须数到额外钩才会输出，所以这里放宽不会单独造成误报。
    return score.coverage >= 0.95 && score.precision >= 0.72 && score.score >= 0.85;
}

std::vector<TemplateScore> scan_line(const cv::Mat& binary,
                                     const std::vector<std::vector<uint8_t>>& tmpl, int anchor_y,
                                     bool center_anchor, bool low_hook) {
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
    const RestResponse response = build_rest_response(binary, tmpl);
    if (response.template_ink <= 0) {
        return hits;
    }
    const RestTemplateMasks masks = build_rest_masks(tmpl);
    const auto gate = [low_hook](const TemplateScore& score) {
        return low_hook ? accepts_low_hook(score) : accepts(score);
    };
    // 响应图是 SIMD 近似（整数和只差浮点累加误差），只用来筛掉不可能过的 x；
    // 真正决定 hit 的位置仍用精确 score_at 复算，保证与旧实现逐位一致。
    constexpr double kResponseMargin = 1e-4;
    const auto near_gate = [low_hook](const TemplateScore& score) {
        if (low_hook) {
            return score.coverage >= 0.90 - kResponseMargin &&
                   score.precision >= 0.66 - kResponseMargin &&
                   score.score >= 0.80 - kResponseMargin;
        }
        return score.coverage >= 0.85 - kResponseMargin &&
               score.precision >= 0.78 - kResponseMargin && score.score >= 0.88 - kResponseMargin;
    };
    const auto near_rescue = [](const TemplateScore& score) {
        return score.coverage >= 0.80 - kResponseMargin &&
               score.precision >= 0.55 - kResponseMargin;
    };
    for (int x = 0; x + w <= binary.cols; ++x) {
        bool potential = false;
        for (const int dy : {0, -2, 2, -1, 1}) {
            const int candidate_y = y + dy;
            if (candidate_y < 0 || candidate_y + h > binary.rows) {
                continue;
            }
            const TemplateScore candidate = response.score_at(x, candidate_y);
            if (near_gate(candidate) || near_rescue(candidate)) {
                potential = true;
                break;
            }
        }
        if (!potential) {
            continue;
        }
        TemplateScore score = score_at(binary, tmpl, x, y);
        if (!gate(score)) {
            for (const int dy : {-2, 2, -1, 1}) {
                const int candidate_y = y + dy;
                if (candidate_y < 0 || candidate_y + h > binary.rows) {
                    continue;
                }
                const TemplateScore candidate = score_at(binary, tmpl, x, candidate_y);
                if (gate(candidate)) {
                    score = candidate;
                    break;
                }
                if (candidate.score > score.score) {
                    score = candidate;
                }
            }
        }
        score.raw_score = score.score;
        if (!gate(score)) {
            // raw 容差形状门不过时，用加权 ZNCC 复核：附着谱线/符干/beam 的休止仍可过；
            // raw 分保留在 raw_score 供诊断/回退。先检查 rescue 的前置门，省掉无望的 ZNCC。
            if (score.coverage >= 0.80 && score.precision >= 0.55) {
                score.weighted_ncc = rest_weighted_zncc(binary, masks, x, score.y);
            }
            const bool rescue = score.weighted_ncc >= kRestRescueWzMin && score.coverage >= 0.80 &&
                                score.precision >= 0.55;
            if (!rescue) {
                continue;
            }
        }
        hits.push_back(score);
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

} // namespace aiaomr::measure::detail::rest
