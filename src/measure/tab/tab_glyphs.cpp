#include "tab_glyphs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "tab_glyph_templates.hpp"

// M3-TAB：品数 0-9 字形分类（判据与分类逻辑；模板数据在 internal/tab_glyph_templates.cpp）。
//
// 归一化口径（与 api.hpp 文件头一致，用户重点确认）：
//   1) 输入是数字块 bbox 内的二值墨迹 mask（裁片灰度按墨/纸中点切分，1=墨、0=纸）；
//   2) 保持长宽比 area-average 缩放到 16x24 画布（letterbox），非字形区域 padding 为 0；
//   3) 字形在画布内居中；
//   4) 对整张 16x24 做 5 抽头可分离高斯（σ≈0.8，系数 1/16-4/16-6/16-4/16-1/16，边缘复制）；
//   5) 画布做 L2 归一，与模板做 cosine；accept_min/margin_min 双闸（第一名分下限 +
//      第一名与第二名分差下限）都过才接受，否则不猜。
//
// 模板有两套：
//   1) 旧印刷号 16x24 二值模板（旧项目 hex 字面量；原模板曾做 dilate×2，这里在分类器构造时
//      生成原图/膨胀 1 次/膨胀 2 次共 3 个粗细变体，兼容 P 页更粗的印刷体）；
//   2) P 三曲实测软模板：从 truth 反推的 k-means 变体（每数字最多 3 个），归一化口径与上面
//      完全一致，16x24 行优先、每像素 2 个 hex 字符 6bit（0x00–0x3f）。P 语料实测软模板
//      覆盖明显优于单用旧二值模板。
// 括号不是品数字形，由 tab_digits 按形状剥离，不进本分类器。

namespace aiaomr::measure::detail {
namespace {

constexpr int kCanonicalWidth = 16;
constexpr int kCanonicalHeight = 24;
constexpr std::size_t kCanvasPixels =
    static_cast<std::size_t>(kCanonicalWidth) * static_cast<std::size_t>(kCanonicalHeight);
// 软模板量化位宽（每像素 2 个 hex 字符，0x00–0x3f）。
constexpr double kSoftLevels = 63.0;

int hex_nibble(char value) {
    if (value >= '0' && value <= '9') {
        return value - '0';
    }
    if (value >= 'a' && value <= 'f') {
        return value - 'a' + 10;
    }
    if (value >= 'A' && value <= 'F') {
        return value - 'A' + 10;
    }
    return 0;
}

// 打包位图：每字节 8 个像素、高位在前（旧 v0 np.unpackbits 口径）。
std::array<uint8_t, kCanvasPixels> decode_old_bitmap(std::string_view hex) {
    std::array<uint8_t, kCanvasPixels> bits{};
    const std::size_t byte_count = hex.size() / 2;
    for (std::size_t index = 0; index < bits.size(); ++index) {
        const std::size_t byte_index = index / 8;
        if (byte_index >= byte_count) {
            break;
        }
        const int byte =
            (hex_nibble(hex[byte_index * 2]) << 4) | hex_nibble(hex[byte_index * 2 + 1]);
        bits[index] = static_cast<uint8_t>((byte >> (7 - static_cast<int>(index % 8))) & 1);
    }
    return bits;
}

// 软模板：每像素 2 个 hex 字符（6bit），行优先 16x24。
std::vector<float> decode_soft_canvas(std::string_view hex) {
    std::vector<float> canvas(kCanvasPixels, 0.0f);
    for (std::size_t index = 0; index < canvas.size(); ++index) {
        const std::size_t offset = index * 2;
        if (offset + 1 >= hex.size()) {
            break;
        }
        const int value = (hex_nibble(hex[offset]) << 4) | hex_nibble(hex[offset + 1]);
        canvas[index] = static_cast<float>(static_cast<double>(value) / kSoftLevels);
    }
    return canvas;
}

const std::array<std::array<uint8_t, kCanvasPixels>, 10>& old_bitmaps() {
    static const std::array<std::array<uint8_t, kCanvasPixels>, 10> bitmaps = [] {
        std::array<std::array<uint8_t, kCanvasPixels>, 10> built{};
        const auto& hexes = old_digit_hex();
        for (std::size_t digit = 0; digit < built.size(); ++digit) {
            built[digit] = decode_old_bitmap(hexes[digit]);
        }
        return built;
    }();
    return bitmaps;
}

// 面积加权重采样（letterbox 目标尺寸接近原尺寸，逐目标像素计算，代价很小）。
std::vector<float> resize_canvas(const std::vector<float>& src, int src_width, int src_height,
                                 int dst_width, int dst_height) {
    std::vector<float> dst(
        static_cast<std::size_t>(dst_width) * static_cast<std::size_t>(dst_height), 0.0f);
    if (src_width <= 0 || src_height <= 0 || dst_width <= 0 || dst_height <= 0) {
        return dst;
    }
    for (int y = 0; y < dst_height; ++y) {
        const double sy0 = static_cast<double>(y) * src_height / dst_height;
        const double sy1 = static_cast<double>(y + 1) * src_height / dst_height;
        const int iy0 = static_cast<int>(std::floor(sy0));
        const int iy1 = std::min(src_height, static_cast<int>(std::ceil(sy1)));
        for (int x = 0; x < dst_width; ++x) {
            const double sx0 = static_cast<double>(x) * src_width / dst_width;
            const double sx1 = static_cast<double>(x + 1) * src_width / dst_width;
            const int ix0 = static_cast<int>(std::floor(sx0));
            const int ix1 = std::min(src_width, static_cast<int>(std::ceil(sx1)));
            double sum = 0.0;
            double weight = 0.0;
            for (int iy = iy0; iy < iy1; ++iy) {
                const double cy = std::min(static_cast<double>(iy + 1), sy1) -
                                  std::max(static_cast<double>(iy), sy0);
                if (cy <= 0.0) {
                    continue;
                }
                for (int ix = ix0; ix < ix1; ++ix) {
                    const double cx = std::min(static_cast<double>(ix + 1), sx1) -
                                      std::max(static_cast<double>(ix), sx0);
                    if (cx <= 0.0) {
                        continue;
                    }
                    sum += static_cast<double>(src[static_cast<std::size_t>(iy) * src_width + ix]) *
                           cy * cx;
                    weight += cy * cx;
                }
            }
            dst[static_cast<std::size_t>(y) * dst_width + x] =
                weight > 0.0 ? static_cast<float>(sum / weight) : 0.0f;
        }
    }
    return dst;
}

// 可分离 5 抽头高斯（σ≈0.8，系数 1/16-4/16-6/16-4/16-1/16），边缘复制。
void blur5(std::vector<float>& canvas, int width, int height) {
    constexpr std::array<float, 5> kKernel = {1.0f / 16.0f, 4.0f / 16.0f, 6.0f / 16.0f,
                                              4.0f / 16.0f, 1.0f / 16.0f};
    std::vector<float> temp(canvas.size(), 0.0f);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float sum = 0.0f;
            for (int delta = -2; delta <= 2; ++delta) {
                const int source = std::clamp(x + delta, 0, width - 1);
                sum += kKernel[static_cast<std::size_t>(delta + 2)] *
                       canvas[static_cast<std::size_t>(y) * width + source];
            }
            temp[static_cast<std::size_t>(y) * width + x] = sum;
        }
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float sum = 0.0f;
            for (int delta = -2; delta <= 2; ++delta) {
                const int source = std::clamp(y + delta, 0, height - 1);
                sum += kKernel[static_cast<std::size_t>(delta + 2)] *
                       temp[static_cast<std::size_t>(source) * width + x];
            }
            canvas[static_cast<std::size_t>(y) * width + x] = sum;
        }
    }
}

std::vector<float> dilate_binary(const std::vector<float>& canvas, int width, int height) {
    std::vector<float> out(canvas.size(), 0.0f);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float ink = 0.0f;
            for (int dy = -1; dy <= 1 && ink == 0.0f; ++dy) {
                const int ny = y + dy;
                if (ny < 0 || ny >= height) {
                    continue;
                }
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = x + dx;
                    if (nx < 0 || nx >= width) {
                        continue;
                    }
                    if (canvas[static_cast<std::size_t>(ny) * width + nx] > 0.5f) {
                        ink = 1.0f;
                        break;
                    }
                }
            }
            out[static_cast<std::size_t>(y) * width + x] = ink;
        }
    }
    return out;
}

std::vector<float> old_canvas_at(int digit, int canvas_width, int canvas_height) {
    const auto& bits = old_bitmaps()[static_cast<std::size_t>(std::clamp(digit, 0, 9))];
    std::vector<float> canonical(bits.begin(), bits.end());
    if (canvas_width == kCanonicalWidth && canvas_height == kCanonicalHeight) {
        return canonical;
    }
    std::vector<float> resized =
        resize_canvas(canonical, kCanonicalWidth, kCanonicalHeight, canvas_width, canvas_height);
    for (float& value : resized) {
        value = value >= 0.5f ? 1.0f : 0.0f;
    }
    return resized;
}

double l2_norm(const std::vector<float>& values) {
    double sum = 0.0;
    for (const float value : values) {
        sum += static_cast<double>(value) * value;
    }
    return std::sqrt(sum);
}

double cosine(const std::vector<float>& left, double left_norm, const std::vector<float>& right,
              double right_norm) {
    if (left_norm <= 0.0 || right_norm <= 0.0) {
        return 0.0;
    }
    double dot = 0.0;
    for (std::size_t index = 0; index < left.size() && index < right.size(); ++index) {
        dot += static_cast<double>(left[index]) * right[index];
    }
    return dot / (left_norm * right_norm);
}

}  // namespace

GlyphClassifier::GlyphClassifier(int canvas_width, int canvas_height, bool video_scale)
    : canvas_width_(std::max(1, canvas_width)), canvas_height_(std::max(1, canvas_height)) {
    // 旧二值模板 3 个粗细变体：原图、膨胀 1、膨胀 2（兼容比旧模板更粗的印刷体）。
    for (int digit = 0; digit < 10; ++digit) {
        std::vector<Template>& templates = digits_[static_cast<std::size_t>(digit)];
        std::vector<float> raw = old_canvas_at(digit, canvas_width_, canvas_height_);
        std::vector<float> dilate1 = dilate_binary(raw, canvas_width_, canvas_height_);
        std::vector<float> dilate2 = dilate_binary(dilate1, canvas_width_, canvas_height_);
        templates.push_back({std::move(raw), 0.0});
        templates.push_back({std::move(dilate1), 0.0});
        templates.push_back({std::move(dilate2), 0.0});
        for (Template& tmpl : templates) {
            tmpl.norm = l2_norm(tmpl.canvas);
        }
    }
    // P 软模板恒定保留（V 语料只出现 1/2/3/4/6/8/9，其余数字靠 P 软模板 + 旧模板兜底）。
    const auto append_soft = [this](const std::vector<SoftTemplateHex>& source) {
        for (const SoftTemplateHex& item : source) {
            std::vector<float> canvas = decode_soft_canvas(item.hex);
            if (canvas_width_ != kCanonicalWidth || canvas_height_ != kCanonicalHeight) {
                canvas = resize_canvas(canvas, kCanonicalWidth, kCanonicalHeight, canvas_width_,
                                       canvas_height_);
            }
            Template tmpl;
            tmpl.norm = l2_norm(canvas);
            tmpl.canvas = std::move(canvas);
            digits_[static_cast<std::size_t>(std::clamp(item.digit, 0, kGlyphClassCount - 1))].push_back(
                std::move(tmpl));
        }
    };
    append_soft(soft_digit_hex());
    // 本项目刻印 SVG 字形（0-9 全字符）：补 P/V 软模板都没覆盖到的数字（V 的 0/5/7）。
    append_soft(svg_soft_digit_hex());
    // 闷音 X：和数字走同一条分类链，标签 10（旧 v0 口径）。
    append_soft(svg_mute_digit_hex());
    if (video_scale) {
        append_soft(video_soft_digit_hex());
        // V 视频字形笔画更细：再加一版 64px 腐蚀过的 thin 模板。
        append_soft(svg_thin_digit_hex());
        append_soft(svg_mute_thin_digit_hex());
    }
    // 5/6 防混淆（负向证据）：只对 5 与 6 统计"相对对方"的判别性像素——
    // 5templates 有墨而 6templates 无墨的像素给 5 加分，反之给 6 加分。
    const std::size_t pixel_count =
        static_cast<std::size_t>(canvas_width_) * static_cast<std::size_t>(canvas_height_);
    std::vector<float> max5(pixel_count, 0.0f);
    std::vector<float> max6(pixel_count, 0.0f);
    for (const Template& tmpl : digits_[5]) {
        for (std::size_t px = 0; px < pixel_count; ++px) {
            max5[px] = std::max(max5[px], tmpl.canvas[px]);
        }
    }
    for (const Template& tmpl : digits_[6]) {
        for (std::size_t px = 0; px < pixel_count; ++px) {
            max6[px] = std::max(max6[px], tmpl.canvas[px]);
        }
    }
    signature_5_.assign(pixel_count, 0.0f);
    signature_6_.assign(pixel_count, 0.0f);
    for (std::size_t px = 0; px < pixel_count; ++px) {
        if (max5[px] >= 0.45f && max6[px] <= 0.10f) {
            signature_5_[px] = 1.0f;
        }
        if (max6[px] >= 0.45f && max5[px] <= 0.10f) {
            signature_6_[px] = 1.0f;
        }
    }
}

GlyphMatch GlyphClassifier::classify(const std::vector<uint8_t>& mask, int mask_width,
                                     int mask_height, double accept_min, double margin_min,
                                     bool allow_mute) const {
    GlyphMatch match;
    const std::vector<float> normalized =
        normalize_glyph_mask(mask, mask_width, mask_height, canvas_width_, canvas_height_);
    const double normalized_norm = l2_norm(normalized);
    if (normalized_norm <= 0.0) {
        return match;
    }
    std::array<double, kGlyphClassCount> scores{};
    const int class_count = allow_mute ? kGlyphClassCount : kGlyphClassCount - 1;
    for (int digit = 0; digit < class_count; ++digit) {
        double best = 0.0;
        for (const Template& tmpl : digits_[static_cast<std::size_t>(digit)]) {
            best = std::max(best, cosine(normalized, normalized_norm, tmpl.canvas, tmpl.norm));
        }
        scores[static_cast<std::size_t>(digit)] = best;
    }
    double best_score = -1.0;
    double second_score = -1.0;
    int second_digit = -1;
    for (int digit = 0; digit < class_count; ++digit) {
        const double score = scores[static_cast<std::size_t>(digit)];
        if (score > best_score) {
            second_score = best_score;
            second_digit = match.digit;
            best_score = score;
            match.digit = digit;
        } else if (score > second_score) {
            second_score = score;
            second_digit = digit;
        }
    }
    match.score = best_score;
    match.margin = best_score - second_score;
    match.accepted = match.digit >= 0 && best_score >= accept_min && match.margin >= margin_min;
    // 5/6 防混淆：模板分接近时先用"相对对方的判别性像素覆盖率"做负向证据打分，
    // 覆盖率高者加分；两边都弱才退回结构特征（5 有顶横杠），仍不明确则拒收。
    if (!match.accepted && best_score >= accept_min && margin_min <= 0.05 &&
        ((match.digit == 6 && second_digit == 5) ||
         (match.digit == 5 && second_digit == 6))) {
        const auto coverage = [this, &normalized](const std::vector<float>& signature) {
            int total = 0;
            int covered = 0;
            for (std::size_t px = 0; px < signature.size(); ++px) {
                if (signature[px] <= 0.0f) {
                    continue;
                }
                ++total;
                if (normalized[px] > 0.15f) {
                    ++covered;
                }
            }
            return total >= 8 ? static_cast<double>(covered) / total : -1.0;
        };
        const double coverage_5 = coverage(signature_5_);
        const double coverage_6 = coverage(signature_6_);
        bool decided = false;
        int chosen = -1;
        if (coverage_5 >= 0.0 && coverage_6 >= 0.0 &&
            std::abs(coverage_5 - coverage_6) >= 0.10) {
            chosen = coverage_5 > coverage_6 ? 5 : 6;
            decided = true;
        } else {
            const int top_rows = std::max(1, canvas_height_ * 2 / 5);
            int top_bar = 0;
            for (int y = 0; y < top_rows; ++y) {
                int run = 0;
                for (int x = 0; x < canvas_width_; ++x) {
                    run += normalized[static_cast<std::size_t>(y) * canvas_width_ + x] > 0.1f
                               ? 1
                               : 0;
                }
                top_bar = std::max(top_bar, run);
            }
            if (top_bar >= canvas_width_ * 3 / 4) {
                chosen = 5;
                decided = true;
            } else if (top_bar <= canvas_width_ / 2) {
                chosen = 6;
                decided = true;
            }
        }
        if (decided) {
            match.digit = chosen;
            match.accepted = true;
            match.margin = std::max(match.margin, margin_min);
        }
    }
    return match;
}

std::vector<float> normalize_glyph_mask(const std::vector<uint8_t>& mask, int mask_width,
                                        int mask_height, int canvas_width, int canvas_height) {
    std::vector<float> canvas(
        static_cast<std::size_t>(std::max(0, canvas_width)) *
            static_cast<std::size_t>(std::max(0, canvas_height)),
        0.0f);
    if (mask_width <= 0 || mask_height <= 0 || canvas_width <= 0 || canvas_height <= 0 ||
        mask.size() <
            static_cast<std::size_t>(mask_width) * static_cast<std::size_t>(mask_height)) {
        return canvas;
    }
    std::vector<float> source(mask.begin(), mask.begin() + static_cast<std::ptrdiff_t>(mask_width) *
                                                          mask_height);
    for (float& value : source) {
        value = value != 0 ? 1.0f : 0.0f;
    }
    const double scale = std::min(static_cast<double>(canvas_width) / mask_width,
                                  static_cast<double>(canvas_height) / mask_height);
    const int resized_width =
        std::clamp(static_cast<int>(std::lround(mask_width * scale)), 1, canvas_width);
    const int resized_height =
        std::clamp(static_cast<int>(std::lround(mask_height * scale)), 1, canvas_height);
    const std::vector<float> resized =
        resize_canvas(source, mask_width, mask_height, resized_width, resized_height);
    const int offset_x = (canvas_width - resized_width) / 2;
    const int offset_y = (canvas_height - resized_height) / 2;
    for (int y = 0; y < resized_height; ++y) {
        for (int x = 0; x < resized_width; ++x) {
            canvas[static_cast<std::size_t>(offset_y + y) * canvas_width + offset_x + x] =
                resized[static_cast<std::size_t>(y) * resized_width + x];
        }
    }
    blur5(canvas, canvas_width, canvas_height);
    return canvas;
}

const std::array<uint8_t, 16 * 24>& old_digit_bitmap(int digit) {
    return old_bitmaps()[static_cast<std::size_t>(std::clamp(digit, 0, 9))];
}

common::Rect draw_digit_glyph(common::Image& image, int x, int y, int height_px, int digit,
                              uint8_t value) {
    const auto& bits = old_digit_bitmap(digit);
    const int height = std::max(1, height_px);
    const int width =
        std::max(1, (kCanonicalWidth * height + kCanonicalHeight / 2) / kCanonicalHeight);
    for (int dy = 0; dy < height; ++dy) {
        const int sy = std::min(kCanonicalHeight - 1, dy * kCanonicalHeight / height);
        const int py = y + dy;
        if (py < 0 || py >= image.height) {
            continue;
        }
        for (int dx = 0; dx < width; ++dx) {
            const int sx = std::min(kCanonicalWidth - 1, dx * kCanonicalWidth / width);
            if (bits[static_cast<std::size_t>(sy) * kCanonicalWidth + sx] == 0) {
                continue;
            }
            const int px = x + dx;
            if (px < 0 || px >= image.width) {
                continue;
            }
            uint8_t* pixel = image.pixel(px, py);
            for (int channel = 0; channel < image.channels; ++channel) {
                pixel[channel] = value;
            }
        }
    }
    return common::Rect{x, y, width, height};
}

}  // namespace aiaomr::measure::detail
