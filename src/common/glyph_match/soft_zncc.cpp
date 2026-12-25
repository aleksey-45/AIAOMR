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

std::array<SoftTemplate, glyph_templates::kClefAccPrototypeCount> make_clef_acc_soft_prototypes() {
    std::array<SoftTemplate, glyph_templates::kClefAccPrototypeCount> bank;
    const auto& records = glyph_templates::clef_acc_prototypes();
    for (std::size_t index = 0; index < bank.size(); ++index) {
        glyph_templates::DecodedClefAccGlyph decoded =
            glyph_templates::decode_clef_acc_prototype(records[index]);
        bank[index] = SoftTemplate{decoded.width, decoded.height, std::move(decoded.alpha)};
    }
    return bank;
}

} // namespace

// 加权 ZNCC 数学从 src/measure/staff/wzncc.cpp 迁入（T02）；float→double 累加、w<=1e-4 跳过、
// Σw<=1e-6 与分母<=1e-12 归零的退化边界与 head 现有行为一致。weight 为空表示均匀权重。
double weighted_zncc(FloatImageView ink, FloatImageView templ, FloatImageView weight,
                     const BinaryImageView* mask, double mask_factor) {
    if (ink.empty() || templ.empty() || ink.width != templ.width || ink.height != templ.height) {
        return 0.0;
    }
    const bool has_weight = !weight.empty();
    if (has_weight && (weight.width != ink.width || weight.height != ink.height)) {
        return 0.0;
    }
    if (mask != nullptr && (mask->width != ink.width || mask->height != ink.height)) {
        return 0.0;
    }
    double sum_w = 0.0;
    double sum_i = 0.0;
    double sum_t = 0.0;
    for (int y = 0; y < ink.height; ++y) {
        for (int x = 0; x < ink.width; ++x) {
            double w = has_weight ? static_cast<double>(weight.at(x, y)) : 1.0;
            if (mask != nullptr && mask->at(x, y) != 0) {
                w *= mask_factor;
            }
            if (w <= 1e-4) {
                continue;
            }
            sum_w += w;
            sum_i += w * static_cast<double>(ink.at(x, y));
            sum_t += w * static_cast<double>(templ.at(x, y));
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
    for (int y = 0; y < ink.height; ++y) {
        for (int x = 0; x < ink.width; ++x) {
            double w = has_weight ? static_cast<double>(weight.at(x, y)) : 1.0;
            if (mask != nullptr && mask->at(x, y) != 0) {
                w *= mask_factor;
            }
            if (w <= 1e-4) {
                continue;
            }
            const double di = static_cast<double>(ink.at(x, y)) - mean_i;
            const double dt = static_cast<double>(templ.at(x, y)) - mean_t;
            cov += w * di * dt;
            var_i += w * di * di;
            var_t += w * dt * dt;
        }
    }
    const double denominator = std::sqrt(var_i * var_t);
    return denominator > 1e-12 ? cov / denominator : 0.0;
}

SoftTemplate resample_soft_template(const SoftTemplate& tmpl, int width, int height) {
    SoftTemplate out;
    if (tmpl.empty() ||
        tmpl.alpha.size() !=
            static_cast<std::size_t>(tmpl.width) * static_cast<std::size_t>(tmpl.height) ||
        width <= 0 || height <= 0) {
        return out;
    }
    out.width = width;
    out.height = height;
    if (width == tmpl.width && height == tmpl.height) {
        out.alpha = tmpl.alpha;
        return out;
    }
    const cv::Mat source(tmpl.height, tmpl.width, CV_32F, const_cast<float*>(tmpl.alpha.data()));
    cv::Mat resized;
    // T01 验证参考：缩小用面积、放大用双线性（与 font_templates.py 参考评分一致）。
    const int interpolation =
        width * height < tmpl.width * tmpl.height ? cv::INTER_AREA : cv::INTER_LINEAR;
    cv::resize(source, resized, cv::Size(width, height), 0.0, 0.0, interpolation);
    out.alpha.assign(resized.ptr<float>(),
                     resized.ptr<float>() +
                         static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    return out;
}

SoftTemplate resample_soft_template_uniform(const SoftTemplate& tmpl, double scale) {
    if (!(scale > 0.0) || !std::isfinite(scale) || tmpl.width <= 0 || tmpl.height <= 0) {
        return {};
    }
    return resample_soft_template(tmpl,
                                  std::max(1, static_cast<int>(std::lround(tmpl.width * scale))),
                                  std::max(1, static_cast<int>(std::lround(tmpl.height * scale))));
}

double soft_zncc_at(FloatImageView ink, const SoftTemplate& tmpl, FloatImageView weight) {
    if (ink.empty() || tmpl.empty()) {
        return 0.0;
    }
    if (!weight.empty() && (weight.width != ink.width || weight.height != ink.height)) {
        return 0.0;
    }
    const SoftTemplate scaled = resample_soft_template(tmpl, ink.width, ink.height);
    if (scaled.empty()) {
        return 0.0;
    }
    const FloatImageView templ_view{scaled.alpha.data(), scaled.width, scaled.height, scaled.width};
    return weighted_zncc(ink, templ_view, weight);
}

std::span<const SoftTemplate> clef_acc_soft_prototypes() {
    static const auto bank = make_clef_acc_soft_prototypes();
    return bank;
}

std::span<const SoftTemplate> clef_acc_soft_prototypes_for_deg(double deg) {
    using Bank = std::array<SoftTemplate, glyph_templates::kClefAccPrototypeCount>;
    static std::map<int, Bank> cache;
    static std::mutex cache_mutex;
    if (!(deg > 0.0) || !std::isfinite(deg)) {
        return {};
    }
    const int key = static_cast<int>(std::lround(deg * 1000.0));
    std::lock_guard<std::mutex> lock(cache_mutex);
    const auto found = cache.find(key);
    if (found != cache.end()) {
        return std::span<const SoftTemplate>(found->second.data(), found->second.size());
    }
    const std::span<const SoftTemplate> base = clef_acc_soft_prototypes();
    const auto& records = glyph_templates::clef_acc_prototypes();
    Bank bank;
    for (std::size_t index = 0; index < bank.size(); ++index) {
        const SoftTemplate& source = base[index];
        const auto& record = records[index];
        if (source.width <= 0 || source.height <= 0) {
            continue;
        }
        const double scale =
            deg * 0.5 * (record.width_deg / source.width + record.height_deg / source.height);
        bank[index] = resample_soft_template_uniform(source, scale);
    }
    return std::span<const SoftTemplate>(cache.emplace(key, std::move(bank)).first->second.data(),
                                         glyph_templates::kClefAccPrototypeCount);
}

ClefAccBankMatch match_soft_bank_at(FloatImageView ink, std::span<const ClefAccKind> candidates,
                                    int x, int y, int w, int h) {
    ClefAccBankMatch result;
    if (ink.empty() || candidates.empty() || w <= 0 || h <= 0 || x < 0 || y < 0 ||
        x + w > ink.width || y + h > ink.height) {
        return result;
    }
    std::vector<float> patch(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0.0f);
    for (int row = 0; row < h; ++row) {
        const float* source =
            ink.data + static_cast<std::size_t>(y + row) * static_cast<std::size_t>(ink.stride) +
            static_cast<std::size_t>(x);
        std::copy(source, source + w, patch.begin() + static_cast<std::size_t>(row) * w);
    }
    const FloatImageView patch_view = float_view(patch, w, h);
    const std::span<const SoftTemplate> bank = clef_acc_soft_prototypes();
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
        for (int offset = 0; offset < count; ++offset) {
            const int index = begin + offset;
            const double ncc = soft_zncc_at(patch_view, bank[static_cast<std::size_t>(index)]);
            if (!have_kind || ncc > kind_best) {
                have_kind = true;
                kind_best = ncc;
                kind_prototype = index;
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
