#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "aiaomr/common/glyph_match/clef_acc_match.hpp"

namespace aiaomr::common::glyph_match {
namespace {

struct PreparedTemplate {
    cv::Mat u8; // CV_8U，0/1
    int ink{0};
};

struct PreparedTarget {
    cv::Mat dilated; // CV_8U，0 边界 3x3 膨胀后的 0/1
};

PreparedTemplate prepare_template(const BinaryTemplate& tmpl) {
    PreparedTemplate prepared;
    if (tmpl.width <= 0 || tmpl.height <= 0) {
        return prepared;
    }
    prepared.u8 = cv::Mat(tmpl.height, tmpl.width, CV_8U, cv::Scalar(0));
    for (int ty = 0; ty < tmpl.height; ++ty) {
        for (int tx = 0; tx < tmpl.width; ++tx) {
            if (tmpl.at(tx, ty) != 0) {
                prepared.u8.at<uint8_t>(ty, tx) = 1;
                ++prepared.ink;
            }
        }
    }
    return prepared;
}

// 旧 rest_template_match.cpp 的目标准备：非 0→1 后做 0 边界 3x3 膨胀。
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

std::array<BinaryTemplate, glyph_templates::kClefAccPrototypeCount>
make_clef_acc_binary_prototypes() {
    std::array<BinaryTemplate, glyph_templates::kClefAccPrototypeCount> bank;
    const auto& records = glyph_templates::clef_acc_prototypes();
    for (std::size_t index = 0; index < bank.size(); ++index) {
        glyph_templates::DecodedClefAccGlyph decoded =
            glyph_templates::decode_clef_acc_prototype(records[index]);
        bank[index] = BinaryTemplate{decoded.width, decoded.height, std::move(decoded.binary)};
    }
    return bank;
}

} // namespace

BinaryTemplate resample_binary_template(const BinaryTemplate& tmpl, int width, int height) {
    BinaryTemplate out;
    if (tmpl.width <= 0 || tmpl.height <= 0 || width <= 0 || height <= 0 ||
        tmpl.pixels.size() !=
            static_cast<std::size_t>(tmpl.width) * static_cast<std::size_t>(tmpl.height)) {
        return out;
    }
    out.width = width;
    out.height = height;
    out.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    for (int y = 0; y < height; ++y) {
        const int sy = std::min(tmpl.height - 1, y * tmpl.height / height);
        for (int x = 0; x < width; ++x) {
            const int sx = std::min(tmpl.width - 1, x * tmpl.width / width);
            out.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(x)] = tmpl.at(sx, sy) != 0 ? 1 : 0;
        }
    }
    return out;
}

BinaryTemplate resample_binary_template_uniform(const BinaryTemplate& tmpl, double scale) {
    if (!(scale > 0.0) || !std::isfinite(scale) || tmpl.width <= 0 || tmpl.height <= 0) {
        return {};
    }
    return resample_binary_template(
        tmpl, std::max(1, static_cast<int>(std::lround(tmpl.width * scale))),
        std::max(1, static_cast<int>(std::lround(tmpl.height * scale))));
}

BinaryTemplate resample_binary_rows(const char* const* rows, int base_width, int base_height,
                                    int width, int height, char ink) {
    BinaryTemplate out;
    if (rows == nullptr || base_width <= 0 || base_height <= 0 || width <= 0 || height <= 0) {
        return out;
    }
    out.width = width;
    out.height = height;
    out.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    for (int y = 0; y < height; ++y) {
        const int sy = std::min(base_height - 1, y * base_height / height);
        for (int x = 0; x < width; ++x) {
            const int sx = std::min(base_width - 1, x * base_width / width);
            out.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                       static_cast<std::size_t>(x)] =
                rows[sy] != nullptr && rows[sy][sx] == ink ? 1 : 0;
        }
    }
    return out;
}

// 1px 容差评分：模板来自清晰字形，实扫/视频帧的笔画会粗一像素或带模糊晕边。
// 覆盖与精确率都允许 1px 邻域，避免把“同一字形、不同笔画厚度”判成不同形状；
// 结构不同的额外墨迹仍在容差之外，会被 precision 拒掉。逻辑与旧 rest 内核逐行等价。
TemplateScore score_binary_at(BinaryImageView binary, const BinaryTemplate& tmpl, int x, int y) {
    TemplateScore result;
    const int h = tmpl.height;
    const int w = tmpl.width;
    if (h <= 0 || w <= 0 ||
        tmpl.pixels.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h) || x < 0 ||
        y < 0 || x + w > binary.width || y + h > binary.height) {
        return result;
    }
    // 模板墨的 3x3 邻域、目标墨的 3x3 邻域先算成 0/1，每个 (tx,ty) 只做常数次查表。
    thread_local std::vector<uint8_t> tmpl_dilated;
    thread_local std::vector<uint8_t> target_rows_or;
    tmpl_dilated.assign(static_cast<std::size_t>(h) * static_cast<std::size_t>(w), 0);
    for (int ty = 0; ty < h; ++ty) {
        for (int tx = 0; tx < w; ++tx) {
            bool any = false;
            for (int dy = -1; dy <= 1 && !any; ++dy) {
                const int ny = ty + dy;
                if (ny < 0 || ny >= h) {
                    continue;
                }
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = tx + dx;
                    if (nx >= 0 && nx < w && tmpl.at(nx, ny) != 0) {
                        any = true;
                        break;
                    }
                }
            }
            tmpl_dilated[static_cast<std::size_t>(ty) * static_cast<std::size_t>(w) +
                         static_cast<std::size_t>(tx)] = any ? 1 : 0;
        }
    }
    // 目标只需 [x-1, x+w] x [y-1, y+h] 的暗像素：每行先做横向 3 邻域 OR，再纵向 OR。
    const int padded_w = w + 2;
    target_rows_or.assign(static_cast<std::size_t>(h + 2) * static_cast<std::size_t>(padded_w), 0);
    for (int r = 0; r < h + 2; ++r) {
        const int gy = y - 1 + r;
        if (gy < 0 || gy >= binary.height) {
            continue;
        }
        const uint8_t* row =
            binary.data + static_cast<std::size_t>(gy) * static_cast<std::size_t>(binary.stride);
        uint8_t* out = target_rows_or.data() +
                       static_cast<std::size_t>(r) * static_cast<std::size_t>(padded_w);
        for (int c = 0; c < w; ++c) {
            const int gx = x - 1 + c;
            bool dark = false;
            for (int k = 0; k < 3 && !dark; ++k) {
                dark = gx + k >= 0 && gx + k < binary.width && row[gx + k] != 0;
            }
            out[c] = dark ? 1 : 0;
        }
    }
    int template_ink = 0;
    int target_ink = 0;
    int covered = 0;
    int explained = 0;
    for (int ty = 0; ty < h; ++ty) {
        const uint8_t* tmpl_row =
            tmpl.pixels.data() + static_cast<std::size_t>(ty) * static_cast<std::size_t>(w);
        const uint8_t* tmpl_dilated_row =
            tmpl_dilated.data() + static_cast<std::size_t>(ty) * static_cast<std::size_t>(w);
        const uint8_t* target_row = binary.data + static_cast<std::size_t>(y + ty) *
                                                      static_cast<std::size_t>(binary.stride);
        const uint8_t* or0 = target_rows_or.data() +
                             static_cast<std::size_t>(ty) * static_cast<std::size_t>(padded_w);
        const uint8_t* or1 = or0 + padded_w;
        const uint8_t* or2 = or1 + padded_w;
        for (int tx = 0; tx < w; ++tx) {
            const bool t = tmpl_row[tx] != 0;
            const bool p = target_row[x + tx] != 0;
            if (t) {
                ++template_ink;
                if ((or0[tx] | or1[tx] | or2[tx]) != 0) {
                    ++covered;
                }
            }
            if (p) {
                ++target_ink;
                if (tmpl_dilated_row[tx] != 0) {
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

std::vector<TemplateScore> scan_line_binary(BinaryImageView binary, const BinaryTemplate& tmpl,
                                            int anchor_y, bool center_anchor,
                                            const ShapeGate& gate) {
    std::vector<TemplateScore> hits;
    if (tmpl.empty()) {
        return hits;
    }
    const int h = tmpl.height;
    const int w = tmpl.width;
    const int y = center_anchor ? anchor_y - h / 2 : anchor_y - (h - 1);
    if (y < 0 || y + h > binary.height) {
        return hits;
    }
    // 垂直 band：候选只试 y±2，模板 1px 邻域最多触到 y-3..y+h+2，band 内评分与整图等价；
    // 只在本带 rows 上建 response（省掉 rest 带外的整格 matchTemplate/转换）。
    // 这两个 px（±2 搜索窗、±3 band）是**机械量**：模板对齐搜索窗与评分内核的 1px Chebyshev
    // 容差绑定（见 glyph_match.hpp 的 score_binary_at 注释），不是「UI vs 墨」的判别，颜色判据
    // 不适用；也不登记 C4/px manifest（新增 px 豁免会被 --strict-evidence 判违规）。
    // 尺度依赖：窗口是绝对 px，不随 deg 放大——模板按 deg 等比缩放后仍只上下试 2px。
    const int band_top = std::max(0, y - 3);
    const int band_bottom = std::min(binary.height, y + h + 3);
    const BinaryImageView band{binary.data + static_cast<std::size_t>(band_top) *
                                                 static_cast<std::size_t>(binary.stride),
                               binary.width, band_bottom - band_top, binary.stride};
    const cv::Mat band_image(band.height, band.width, CV_8U, const_cast<uint8_t*>(band.data),
                             static_cast<std::size_t>(band.stride));
    const PreparedTemplate prepared = prepare_template(tmpl);
    if (prepared.ink <= 0 || band.width < w || band.height < h) {
        return hits;
    }
    const PreparedTarget target = prepare_target(band_image);
    const int out_w = band.width - w + 1;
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
            if (candidate_y < 0 || candidate_y + h > binary.height) {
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
    cv::Mat coverage = cv::Mat::zeros(band.height - h + 1, out_w, CV_32F);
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
    // precision/score 只在 coverage 通过后由精确 score_binary_at 复算，且只复算粗筛通过的 dy。
    const auto coverage_ok = [&coverage, min_covered](int x, int y) {
        return static_cast<double>(coverage.at<float>(y, x)) >= min_covered;
    };
    for (int x = 0; x < out_w; ++x) {
        if (possible_x[static_cast<std::size_t>(x)] == 0) {
            continue;
        }
        for (const int dy : {0, -2, 2, -1, 1}) {
            const int candidate_y = y + dy;
            if (candidate_y < 0 || candidate_y + h > binary.height) {
                continue;
            }
            const int band_y = candidate_y - band_top;
            if (!coverage_ok(x, band_y)) {
                continue;
            }
            TemplateScore score = score_binary_at(band, tmpl, x, band_y);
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
            // NMS 去重半径：半个模板宽（随 deg 缩放），下限 4px；与 1px 容差同属机械量，
            // 不参与「UI vs 墨」判别，也不登记 C4/px manifest。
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

std::span<const BinaryTemplate> clef_acc_binary_prototypes() {
    static const auto bank = make_clef_acc_binary_prototypes();
    return bank;
}

std::span<const BinaryTemplate> clef_acc_binary_prototypes_for_deg(double deg) {
    using Bank = std::array<BinaryTemplate, glyph_templates::kClefAccPrototypeCount>;
    static std::map<int, Bank> cache;
    static std::mutex cache_mutex;
    if (!(deg > 0.0) || !std::isfinite(deg)) {
        return {};
    }
    const int key = static_cast<int>(std::lround(deg * 1000.0));
    std::lock_guard<std::mutex> lock(cache_mutex);
    const auto found = cache.find(key);
    if (found != cache.end()) {
        return std::span<const BinaryTemplate>(found->second.data(), found->second.size());
    }
    const std::span<const BinaryTemplate> base = clef_acc_binary_prototypes();
    const auto& records = glyph_templates::clef_acc_prototypes();
    Bank bank;
    for (std::size_t index = 0; index < bank.size(); ++index) {
        const BinaryTemplate& source = base[index];
        const auto& record = records[index];
        if (source.width <= 0 || source.height <= 0) {
            continue;
        }
        // width_deg/height_deg 是源 tight bbox/128；两轴都按同一 deg 物理尺度等比缩放。
        const double scale =
            deg * 0.5 * (record.width_deg / source.width + record.height_deg / source.height);
        bank[index] = resample_binary_template_uniform(source, scale);
    }
    return std::span<const BinaryTemplate>(cache.emplace(key, std::move(bank)).first->second.data(),
                                           glyph_templates::kClefAccPrototypeCount);
}

ClefAccBankMatch match_binary_bank_at(BinaryImageView binary,
                                      std::span<const ClefAccKind> candidates, int x, int y, int w,
                                      int h) {
    ClefAccBankMatch result;
    if (binary.empty() || candidates.empty() || w <= 0 || h <= 0 || x < 0 || y < 0 ||
        x + w > binary.width || y + h > binary.height) {
        return result;
    }
    const std::span<const BinaryTemplate> bank = clef_acc_binary_prototypes();
    std::array<bool, 5> seen{};
    bool have_second = false;
    for (const ClefAccKind kind : candidates) {
        const int kind_index = static_cast<int>(kind);
        if (kind_index < 0 || kind_index >= 5 || seen[static_cast<std::size_t>(kind_index)]) {
            continue;
        }
        seen[static_cast<std::size_t>(kind_index)] = true;
        const int begin = glyph_templates::clef_acc_kind_begin(kind);
        const int count = glyph_templates::clef_acc_kind_count(kind);
        bool have_kind = false;
        double kind_best = 0.0;
        int kind_prototype = -1;
        TemplateScore kind_score;
        for (int offset = 0; offset < count; ++offset) {
            const int index = begin + offset;
            const BinaryTemplate& base = bank[static_cast<std::size_t>(index)];
            const BinaryTemplate scaled = resample_binary_template(base, w, h);
            const TemplateScore score = score_binary_at(binary, scaled, x, y);
            if (!have_kind || score.score > kind_best) {
                have_kind = true;
                kind_best = score.score;
                kind_prototype = index;
                kind_score = score;
            }
        }
        if (!have_kind) {
            continue;
        }
        result.kind_scores[static_cast<std::size_t>(kind_index)] = kind_best;
        result.kind_prototypes[static_cast<std::size_t>(kind_index)] = kind_prototype;
        if (result.kind < 0 || kind_best > result.score) {
            if (result.kind >= 0) {
                result.second_score = result.score;
                have_second = true;
            }
            result.kind = kind_index;
            result.prototype = kind_prototype;
            result.score = kind_best;
            result.coverage = kind_score.coverage;
            result.precision = kind_score.precision;
        } else if (!have_second || kind_best > result.second_score) {
            result.second_score = kind_best;
            have_second = true;
        }
    }
    if (result.kind < 0) {
        return result;
    }
    if (!have_second) {
        result.second_score = 0.0;
    }
    result.margin = result.score - result.second_score;
    return result;
}

} // namespace aiaomr::common::glyph_match
