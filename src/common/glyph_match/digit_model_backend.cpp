#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

// 灰度模型后端 A/B（2027-01-03）：环境变量 AIAOMR_DIGIT_BACKEND=mlp|dualsvm 时启用；未设或 b0
// 时 classify_model_digit 返回 nullopt，调用方保持原 B0 路径。输入与训练 gray_quant_l2_v1 同口径：
// ink=(255-gray)/255 → 等比 area letterbox 16x24 → 5-tap 高斯 [1,4,6,4,1]/16 → floor(x*255+0.5)。

namespace aiaomr::common::glyph_match {
namespace {

#include "digit_model_data.inc"

constexpr int kWidth = kDigitCanvasWidth;
constexpr int kHeight = kDigitCanvasHeight;
constexpr int kPixels = kDigitCanvasPixels;
constexpr int kDigitCount = kDigitClassCount - 1;
constexpr int kPixelDim = 384;
constexpr int kHogDim = 540;
constexpr double kTauMlp64Nt = 0.6999027729034424;
constexpr double kTauDualLinearSvm = 0.6288172026063013;
constexpr double kPi = 3.14159265358979323846;

enum class Backend { kBaseline, kMlp64Nt, kDualLinearSvm };

Backend parse_backend() {
    const char* raw = std::getenv("AIAOMR_DIGIT_BACKEND");
    if (raw == nullptr || raw[0] == '\0' || std::string_view(raw) == "b0") {
        return Backend::kBaseline;
    }
    const std::string_view value(raw);
    if (value == "mlp") {
        return Backend::kMlp64Nt;
    }
    if (value == "dualsvm") {
        return Backend::kDualLinearSvm;
    }
    static bool warned = false;
    if (!warned) {
        warned = true;
        std::fprintf(stderr, "[digit-model] unknown AIAOMR_DIGIT_BACKEND='%s'; using b0\n", raw);
    }
    return Backend::kBaseline;
}

// 与 export_release._area_weights 同一构造：dst 行 × src 列，按源像素重叠长度加权。
std::vector<double> area_weights(int src, int dst) {
    std::vector<double> matrix(static_cast<std::size_t>(dst) * src, 0.0);
    for (int out = 0; out < dst; ++out) {
        const double start = static_cast<double>(out) * src / dst;
        const double end = static_cast<double>(out + 1) * src / dst;
        const int first = static_cast<int>(std::floor(start));
        const int last = std::min(src, static_cast<int>(std::ceil(end)));
        for (int in = first; in < last; ++in) {
            const double overlap =
                std::min(in + 1.0, end) - std::max(static_cast<double>(in), start);
            if (overlap > 0.0) {
                matrix[static_cast<std::size_t>(out) * src + in] = overlap / (end - start);
            }
        }
    }
    return matrix;
}

void normalize_gray_canvas(const GrayImageView& gray, std::uint8_t* out) {
    const int src_w = gray.width;
    const int src_h = gray.height;
    std::vector<double> ink(static_cast<std::size_t>(src_w) * src_h);
    for (int y = 0; y < src_h; ++y) {
        for (int x = 0; x < src_w; ++x) {
            ink[static_cast<std::size_t>(y) * src_w + x] = (255.0 - gray.at(x, y)) / 255.0;
        }
    }
    const double scale =
        std::min(static_cast<double>(kWidth) / src_w, static_cast<double>(kHeight) / src_h);
    const int resized_w =
        std::max(1, std::min(kWidth, static_cast<int>(std::floor(src_w * scale + 0.5))));
    const int resized_h =
        std::max(1, std::min(kHeight, static_cast<int>(std::floor(src_h * scale + 0.5))));
    const std::vector<double> rows = area_weights(src_h, resized_h);
    const std::vector<double> cols = area_weights(src_w, resized_w);
    std::vector<double> temp(static_cast<std::size_t>(resized_h) * src_w);
    for (int oy = 0; oy < resized_h; ++oy) {
        for (int ix = 0; ix < src_w; ++ix) {
            double sum = 0.0;
            for (int iy = 0; iy < src_h; ++iy) {
                sum += rows[static_cast<std::size_t>(oy) * src_h + iy] *
                       ink[static_cast<std::size_t>(iy) * src_w + ix];
            }
            temp[static_cast<std::size_t>(oy) * src_w + ix] = sum;
        }
    }
    std::vector<float> canvas(kPixels, 0.0f);
    const int offset_x = (kWidth - resized_w) / 2;
    const int offset_y = (kHeight - resized_h) / 2;
    for (int oy = 0; oy < resized_h; ++oy) {
        for (int ox = 0; ox < resized_w; ++ox) {
            double sum = 0.0;
            for (int ix = 0; ix < src_w; ++ix) {
                sum += temp[static_cast<std::size_t>(oy) * src_w + ix] *
                       cols[static_cast<std::size_t>(ox) * src_w + ix];
            }
            canvas[static_cast<std::size_t>(oy + offset_y) * kWidth + (ox + offset_x)] =
                static_cast<float>(sum);
        }
    }
    constexpr float kKernel[5] = {1.0f / 16.0f, 4.0f / 16.0f, 6.0f / 16.0f, 4.0f / 16.0f,
                                  1.0f / 16.0f};
    float horizontal[kPixels] = {};
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            float sum = 0.0f;
            for (int k = 0; k < 5; ++k) {
                const int sx = std::clamp(x + k - 2, 0, kWidth - 1);
                sum += kKernel[k] * canvas[static_cast<std::size_t>(y) * kWidth + sx];
            }
            horizontal[static_cast<std::size_t>(y) * kWidth + x] = sum;
        }
    }
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            float sum = 0.0f;
            for (int k = 0; k < 5; ++k) {
                const int sy = std::clamp(y + k - 2, 0, kHeight - 1);
                sum += kKernel[k] * horizontal[static_cast<std::size_t>(sy) * kWidth + x];
            }
            const float quantized = std::floor(sum * 255.0f + 0.5f);
            out[static_cast<std::size_t>(y) * kWidth + x] =
                static_cast<std::uint8_t>(std::clamp(static_cast<int>(quantized), 0, 255));
        }
    }
}

void pixel_l2(const std::uint8_t* img, float* out) {
    double norm2 = 0.0;
    for (int i = 0; i < kPixels; ++i) {
        const double value = static_cast<double>(img[i]) / 255.0;
        out[i] = static_cast<float>(value);
        norm2 += value * value;
    }
    double norm = std::sqrt(norm2);
    if (norm < 1e-12) {
        norm = 1e-12;
    }
    for (int i = 0; i < kPixels; ++i) {
        out[i] = static_cast<float>(static_cast<double>(out[i]) / norm);
    }
}

void hog_features(const std::uint8_t* img, float* out) {
    constexpr int kOrientBins = 9;
    constexpr int kCellsX = 4;
    constexpr int kCellsY = 6;
    constexpr int kBlockCols = 3;
    constexpr int kBlockRows = 5;
    constexpr int kBlockCells = 2;
    constexpr int kBlockDim = kBlockCells * kBlockCells * kOrientBins;
    double hist[kCellsY][kCellsX][kOrientBins] = {};
    for (int y = 1; y < kHeight - 1; ++y) {
        for (int x = 1; x < kWidth - 1; ++x) {
            const double xr = static_cast<double>(img[y * kWidth + (x + 1)]) / 255.0;
            const double xl = static_cast<double>(img[y * kWidth + (x - 1)]) / 255.0;
            const double yd = static_cast<double>(img[(y + 1) * kWidth + x]) / 255.0;
            const double yu = static_cast<double>(img[(y - 1) * kWidth + x]) / 255.0;
            const double gx = xr - xl;
            const double gy = yd - yu;
            const double magnitude = std::sqrt(gx * gx + gy * gy);
            double degrees = std::atan2(gy, gx) * (180.0 / kPi);
            degrees = std::fmod(degrees, 180.0);
            if (degrees < 0.0) {
                degrees += 180.0;
            }
            const int bin = static_cast<int>(degrees / 20.0) % kOrientBins;
            hist[y / 4][x / 4][bin] += magnitude;
        }
    }
    double block[kHogDim];
    int pos = 0;
    for (int by = 0; by < kBlockRows; ++by) {
        for (int bx = 0; bx < kBlockCols; ++bx) {
            double vec[kBlockDim];
            int t = 0;
            for (int dy = 0; dy < kBlockCells; ++dy) {
                for (int dx = 0; dx < kBlockCells; ++dx) {
                    for (int b = 0; b < kOrientBins; ++b) {
                        vec[t++] = hist[by + dy][bx + dx][b];
                    }
                }
            }
            double sum_sq = 0.0;
            for (int k = 0; k < kBlockDim; ++k) {
                sum_sq += vec[k] * vec[k];
            }
            const double inv = 1.0 / std::sqrt(sum_sq + 1e-6);
            for (int k = 0; k < kBlockDim; ++k) {
                block[pos++] = vec[k] * inv;
            }
        }
    }
    double norm2 = 0.0;
    for (int i = 0; i < kHogDim; ++i) {
        norm2 += block[i] * block[i];
    }
    double norm = std::sqrt(norm2);
    if (norm < 1e-12) {
        norm = 1e-12;
    }
    for (int i = 0; i < kHogDim; ++i) {
        out[i] = static_cast<float>(block[i] / norm);
    }
}

void linear_forward(const float* w, const float* b, const float* x, int out_dim, int in_dim,
                    float* out) {
    for (int o = 0; o < out_dim; ++o) {
        const float* row = w + static_cast<std::size_t>(o) * in_dim;
        float s0 = b[o];
        float s1 = 0.0f;
        float s2 = 0.0f;
        float s3 = 0.0f;
        int i = 0;
        for (; i + 3 < in_dim; i += 4) {
            s0 += row[i] * x[i];
            s1 += row[i + 1] * x[i + 1];
            s2 += row[i + 2] * x[i + 2];
            s3 += row[i + 3] * x[i + 3];
        }
        float sum = (s0 + s1) + (s2 + s3);
        for (; i < in_dim; ++i) {
            sum += row[i] * x[i];
        }
        out[o] = sum;
    }
}

struct Scores {
    std::array<double, kDigitClassCount> cls{};
    double gate{0.0};
};

Scores score_mlp(const std::uint8_t* img) {
    float feature[kPixelDim];
    pixel_l2(img, feature);
    float hidden[64];
    linear_forward(kMlp64NtW1, kMlp64NtB1, feature, 64, kPixelDim, hidden);
    for (float& value : hidden) {
        if (value < 0.0f) {
            value = 0.0f;
        }
    }
    float logits[kDigitClassCount];
    linear_forward(kMlp64NtW, kMlp64NtB, hidden, kDigitClassCount, 64, logits);
    Scores scores;
    const float max_logit = *std::max_element(logits, logits + kDigitClassCount);
    double total = 0.0;
    for (int i = 0; i < kDigitClassCount; ++i) {
        const double value = std::exp(static_cast<double>(logits[i] - max_logit));
        scores.cls[static_cast<std::size_t>(i)] = value;
        total += value;
    }
    for (double& value : scores.cls) {
        value /= total;
        scores.gate = std::max(scores.gate, value);
    }
    return scores;
}

Scores score_dual(const std::uint8_t* img) {
    float feature[kHogDim];
    hog_features(img, feature);
    float cls[kDigitClassCount];
    linear_forward(kDualLinearSvmW, kDualLinearSvmB, feature, kDigitClassCount, kHogDim, cls);
    Scores scores;
    for (int i = 0; i < kDigitClassCount; ++i) {
        scores.cls[static_cast<std::size_t>(i)] = static_cast<double>(cls[i]);
    }
    double reject = kDualLinearSvmRejB[0];
    for (int i = 0; i < kHogDim; ++i) {
        reject += static_cast<double>(kDualLinearSvmRejW[i]) *
                  static_cast<double>(feature[i]);
    }
    scores.gate = reject;
    return scores;
}

GlyphMatch select_match(const Scores& scores, double tau, bool allow_mute) {
    GlyphMatch match;
    match.scores.fill(-std::numeric_limits<double>::infinity());
    for (int i = 0; i < kDigitClassCount; ++i) {
        match.scores[static_cast<std::size_t>(i)] = scores.cls[static_cast<std::size_t>(i)];
    }
    const bool gate = scores.gate >= tau;
    int best_all = 0;
    for (int i = 1; i < kDigitClassCount; ++i) {
        if (scores.cls[static_cast<std::size_t>(i)] >
            scores.cls[static_cast<std::size_t>(best_all)]) {
            best_all = i;
        }
    }
    if (allow_mute) {
        int runner_up = best_all == 0 ? 1 : 0;
        for (int i = 0; i < kDigitClassCount; ++i) {
            if (i != best_all && scores.cls[static_cast<std::size_t>(i)] >
                                    scores.cls[static_cast<std::size_t>(runner_up)]) {
                runner_up = i;
            }
        }
        match.digit = best_all;
        match.score = scores.cls[static_cast<std::size_t>(best_all)];
        match.margin = match.score - scores.cls[static_cast<std::size_t>(runner_up)];
        match.accepted = gate;
        return match;
    }
    int best_digit = 0;
    for (int i = 1; i < kDigitCount; ++i) {
        if (scores.cls[static_cast<std::size_t>(i)] >
            scores.cls[static_cast<std::size_t>(best_digit)]) {
            best_digit = i;
        }
    }
    int runner_up = best_digit == 0 ? 1 : 0;
    for (int i = 0; i < kDigitCount; ++i) {
        if (i != best_digit && scores.cls[static_cast<std::size_t>(i)] >
                                scores.cls[static_cast<std::size_t>(runner_up)]) {
            runner_up = i;
        }
    }
    match.digit = best_digit;
    match.score = scores.cls[static_cast<std::size_t>(best_digit)];
    match.margin = match.score - scores.cls[static_cast<std::size_t>(runner_up)];
    match.accepted = gate && best_all != kMuteDigitLabel;
    return match;
}

} // namespace

DigitModelBackend digit_model_backend() {
    switch (parse_backend()) {
        case Backend::kMlp64Nt:
            return DigitModelBackend::kMlp64Nt;
        case Backend::kDualLinearSvm:
            return DigitModelBackend::kDualLinearSvm;
        case Backend::kBaseline:
            break;
    }
    return DigitModelBackend::kBaseline;
}

std::optional<GlyphMatch> classify_model_digit(GrayImageView gray, bool allow_mute) {
    const Backend backend = parse_backend();
    if (backend == Backend::kBaseline) {
        return std::nullopt;
    }
    if (gray.empty()) {
        GlyphMatch empty;
        empty.scores.fill(-std::numeric_limits<double>::infinity());
        return empty;
    }
    std::uint8_t image[kPixels];
    normalize_gray_canvas(gray, image);
    const bool mlp = backend == Backend::kMlp64Nt;
    const Scores scores = mlp ? score_mlp(image) : score_dual(image);
    return select_match(scores, mlp ? kTauMlp64Nt : kTauDualLinearSvm, allow_mute);
}

} // namespace aiaomr::common::glyph_match
