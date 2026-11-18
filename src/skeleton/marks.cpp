#include "marks.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::skeleton::detail {
namespace {

constexpr int kGlyphCanvasWidth = GlyphCanvas::kWidth;
constexpr int kGlyphCanvasHeight = GlyphCanvas::kHeight;
// 旧 v0 tab/glyphs.py：归一化画布 16x24、高斯 sigma 0.8、bit 阈值 0.30。
constexpr double kTemplateBlurSigma = 0.8;
constexpr double kTemplateBitThreshold = 0.30;

// 印刷数字/拍号数字模板数据来自旧 v0 skeleton_const.py 的 _TEXT_DIGITS_HEX /
// _TIMESIG_DIGITS_HEX（16x24 二值掩码按行打包成 hex），此处按行解码复用。
constexpr std::array<std::string_view, 10> kTextDigitHex = {
    "0ff01ff83e7c3c3c781ef81ff81ff81ff80ff00ff00ff00ff00ff00ff00ff01ff81ff81ff81f781e3c3c3e7c1ff80ff0",
    "07800f801f8007800780038003800380038003800380038003800380038003800380038003800380038007c007c00fe0",
    "1ff01ff83ffc7cfef07ee03e001e001e001e001c003c00380038007000e000c00180030006000c011c077fffffffffff",
    "0ff01ff83ff8707c603c003c003c00380078007001f003fc03fc00fe003f001f001f000f000e001e001cfc38fff0ffe0",
    "007c007c00fc00fc01fc03fc03fc077c0e7c1c7c1c7c387c707cf07cffffffffffff007c007c007c007c007c00380038",
    "07fe07fe0ffc0e001c003c003f007fc03ff00ff801fc007c003e001e001f001f000e000e001c003cf078fff0ffe0ffc0",
    "00fc01f003c00f801f001e003c003c007de0fff8fffcf83ef03ff01ff01ff01ff00ff00ff81ff81e781c3c381e701ff0",
    "7fff7ffffffef03cc01c801c00380038003800700070007000f000e000e001c001c001c003c003800380078007000700",
    "1ff03c78783cf01ef01ef01ef81cfc3c7e783ff01fe00fe00ff03ff878fcf87ef03ef01ff01ff00ff01e781c3c381ff0",
    "1ff01ff03c78f83cf03cf03ef01ff01ff01ff01ff81ffc3f3ffe1ffe077c007c007800f001f003e007801f007e00",
};
constexpr std::array<std::string_view, 2> kBeatTypeDigitHex = {
    "00000000000038fcf87ffc7ffc3ffe3ffe7ffc7f7c7f00fe01f007c00f803fc37ffffffffffffffee3fc000000000000",
    "00000000000007e007e00fe00ff80ff81ff81ff81ff83cf879f8f9fcffffffffffff01f801f803fc07fe000000000000",
};
// 旧 v0 skeleton_const.py 的 TEXT_DIGIT_ACCEPT / TIMESIG_DIGIT_ACCEPT 改为
// thresholds.marks.text_digit_accept / beat_type_digit_accept（默认同旧值 0.75）。

uint8_t hex_value(char character) {
    if (character >= '0' && character <= '9') {
        return static_cast<uint8_t>(character - '0');
    }
    if (character >= 'a' && character <= 'f') {
        return static_cast<uint8_t>(character - 'a' + 10);
    }
    if (character >= 'A' && character <= 'F') {
        return static_cast<uint8_t>(character - 'A' + 10);
    }
    return 0;
}

std::vector<uint8_t> decode_hex_bytes(std::string_view hex) {
    std::vector<uint8_t> bytes;
    bytes.reserve(hex.size() / 2);
    for (std::size_t index = 0; index + 1 < hex.size(); index += 2) {
        bytes.push_back(static_cast<uint8_t>((hex_value(hex[index]) << 4) |
                                             hex_value(hex[index + 1])));
    }
    return bytes;
}

std::vector<uint8_t> component_bits(const InkBand& band, int x, int y, int width, int height) {
    std::vector<uint8_t> bits;
    if (width <= 0 || height <= 0) {
        return bits;
    }
    bits.reserve(static_cast<std::size_t>(width) * height);
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            bits.push_back(band.at(x + column, y + row));
        }
    }
    return bits;
}

GlyphCanvas canvas_from_mat(const cv::Mat& mat) {
    GlyphCanvas canvas;
    for (int row = 0; row < canvas.kHeight; ++row) {
        for (int column = 0; column < canvas.kWidth; ++column) {
            canvas.values[static_cast<std::size_t>(row) * canvas.kWidth + column] =
                mat.at<float>(row, column);
        }
    }
    return canvas;
}

}  // namespace

InkBand ink_band(const Gray& gray, double cut, int x0, int y0, int x1, int y1,
                 const std::vector<float>& erase_rows, int erase_pad,
                 bool erase_wide_rows) {
    InkBand band;
    if (gray.empty()) {
        return band;
    }
    const int left = std::clamp(x0, 0, gray.width);
    const int top = std::clamp(y0, 0, gray.height);
    const int right = std::clamp(x1, 0, gray.width);
    const int bottom = std::clamp(y1, 0, gray.height);
    if (right <= left || bottom <= top) {
        return band;
    }
    band.origin_x = left;
    band.origin_y = top;
    band.width = right - left;
    band.height = bottom - top;
    band.bits.resize(static_cast<std::size_t>(band.width) * band.height);
    for (int row = 0; row < band.height; ++row) {
        for (int column = 0; column < band.width; ++column) {
            band.bits[static_cast<std::size_t>(row) * band.width + column] =
                gray.at(left + column, top + row) < cut ? 1 : 0;
        }
    }
    for (const float line_y : erase_rows) {
        const int center = static_cast<int>(std::lround(line_y)) - top;
        for (int delta = -erase_pad; delta <= erase_pad; ++delta) {
            const int row = center + delta;
            if (row < 0 || row >= band.height) {
                continue;
            }
            std::fill(band.bits.begin() + static_cast<std::size_t>(row) * band.width,
                      band.bits.begin() + static_cast<std::size_t>(row + 1) * band.width,
                      static_cast<uint8_t>(0));
        }
    }
    if (erase_wide_rows) {
        // 谱线中心是从横线 run 估的，真实线位可能差 1–2px（deg 大时更明显）；残线会让所有
        // 列都带墨，列 run 把整个 header 并成一块。这里按"行墨迹 >= 80% 带宽"兜底抹掉。
        std::vector<int> wide_rows;
        for (int row = 0; row < band.height; ++row) {
            int count = 0;
            for (int column = 0; column < band.width; ++column) {
                count += band.at(column, row) != 0 ? 1 : 0;
            }
            if (count >= band.width * 0.8) {
                wide_rows.push_back(row);
            }
        }
        for (const int row : wide_rows) {
            for (int delta = -erase_pad; delta <= erase_pad; ++delta) {
                const int target = row + delta;
                if (target < 0 || target >= band.height) {
                    continue;
                }
                std::fill(band.bits.begin() + static_cast<std::size_t>(target) * band.width,
                          band.bits.begin() + static_cast<std::size_t>(target + 1) * band.width,
                          static_cast<uint8_t>(0));
            }
        }
    }
    return band;
}

std::vector<GlyphComponent> glyph_components(const InkBand& band) {
    std::vector<GlyphComponent> components;
    if (band.empty()) {
        return components;
    }
    cv::Mat mask(band.height, band.width, CV_8UC1);
    for (int row = 0; row < band.height; ++row) {
        for (int column = 0; column < band.width; ++column) {
            mask.at<uchar>(row, column) = band.at(column, row) != 0 ? 1 : 0;
        }
    }
    cv::Mat labels;
    cv::Mat stats;
    cv::Mat centroids;
    const int count = cv::connectedComponentsWithStats(mask, labels, stats, centroids, 8, CV_32S);
    components.reserve(static_cast<std::size_t>(std::max(0, count - 1)));
    for (int index = 1; index < count; ++index) {
        GlyphComponent component;
        component.x = stats.at<int>(index, cv::CC_STAT_LEFT);
        component.y = stats.at<int>(index, cv::CC_STAT_TOP);
        component.width = stats.at<int>(index, cv::CC_STAT_WIDTH);
        component.height = stats.at<int>(index, cv::CC_STAT_HEIGHT);
        component.area = stats.at<int>(index, cv::CC_STAT_AREA);
        components.push_back(component);
    }
    return components;
}

std::vector<ColumnRun> column_runs(const InkBand& band, int min_width) {
    std::vector<ColumnRun> runs;
    if (band.empty()) {
        return runs;
    }
    std::vector<int> ink_columns;
    ink_columns.reserve(static_cast<std::size_t>(band.width));
    for (int column = 0; column < band.width; ++column) {
        for (int row = 0; row < band.height; ++row) {
            if (band.at(column, row) != 0) {
                ink_columns.push_back(column);
                break;
            }
        }
    }
    std::size_t index = 0;
    while (index < ink_columns.size()) {
        const int start = ink_columns[index];
        int end = start;
        while (index + 1 < ink_columns.size() && ink_columns[index + 1] == end + 1) {
            ++index;
            end = ink_columns[index];
        }
        ++index;
        if (end - start + 1 < std::max(1, min_width)) {
            continue;
        }
        ColumnRun run;
        run.x0 = start;
        run.x1 = end;
        run.top = band.height;
        run.bottom = -1;
        for (int row = 0; row < band.height; ++row) {
            for (int column = start; column <= end; ++column) {
                if (band.at(column, row) != 0) {
                    run.top = std::min(run.top, row);
                    run.bottom = std::max(run.bottom, row);
                    break;
                }
            }
        }
        if (run.bottom >= run.top) {
            runs.push_back(run);
        }
    }
    return runs;
}

GlyphCanvas decode_canvas(std::string_view hex) {
    GlyphCanvas canvas;
    const std::vector<uint8_t> bytes = decode_hex_bytes(hex);
    const std::size_t total = static_cast<std::size_t>(canvas.kWidth) * canvas.kHeight;
    for (std::size_t index = 0; index < total; ++index) {
        const std::size_t byte_index = index / 8;
        if (byte_index >= bytes.size()) {
            break;
        }
        const int bit = (bytes[byte_index] >> (7 - static_cast<int>(index % 8))) & 1;
        canvas.values[index] =
            static_cast<float>(bit) > kTemplateBitThreshold ? 1.0f : 0.0f;
    }
    return canvas;
}

GlyphCanvas normalize_mask(const std::vector<uint8_t>& bits, int width, int height) {
    GlyphCanvas canvas;
    if (width <= 0 || height <= 0 || bits.size() < static_cast<std::size_t>(width) * height) {
        return canvas;
    }
    cv::Mat mask(height, width, CV_32FC1);
    for (int row = 0; row < height; ++row) {
        for (int column = 0; column < width; ++column) {
            mask.at<float>(row, column) =
                bits[static_cast<std::size_t>(row) * width + column] != 0 ? 1.0f : 0.0f;
        }
    }
    const double scale = std::min(static_cast<double>(kGlyphCanvasWidth) / width,
                                  static_cast<double>(kGlyphCanvasHeight) / height);
    const int new_width = std::max(1, static_cast<int>(std::lround(width * scale)));
    const int new_height = std::max(1, static_cast<int>(std::lround(height * scale)));
    cv::Mat resized;
    cv::resize(mask, resized, cv::Size(new_width, new_height), 0.0, 0.0, cv::INTER_AREA);
    cv::Mat full = cv::Mat::zeros(kGlyphCanvasHeight, kGlyphCanvasWidth, CV_32FC1);
    const int offset_x = (kGlyphCanvasWidth - new_width) / 2;
    const int offset_y = (kGlyphCanvasHeight - new_height) / 2;
    resized.copyTo(full(cv::Rect(offset_x, offset_y, new_width, new_height)));
    cv::Mat blurred;
    cv::GaussianBlur(full, blurred, cv::Size(0, 0), kTemplateBlurSigma);
    return canvas_from_mat(blurred);
}

GlyphCanvas normalize_component(const InkBand& band, const GlyphComponent& component) {
    return normalize_mask(component_bits(band, component.x, component.y, component.width,
                                         component.height),
                          component.width, component.height);
}

double canvas_cosine(const GlyphCanvas& a, const GlyphCanvas& b) {
    double dot = 0.0;
    double norm_a = 0.0;
    double norm_b = 0.0;
    for (std::size_t index = 0; index < a.values.size(); ++index) {
        dot += static_cast<double>(a.values[index]) * b.values[index];
        norm_a += static_cast<double>(a.values[index]) * a.values[index];
        norm_b += static_cast<double>(b.values[index]) * b.values[index];
    }
    const double denominator = std::sqrt(norm_a) * std::sqrt(norm_b);
    if (!(denominator > 0.0)) {
        return 0.0;
    }
    return dot / denominator;
}

const DigitTemplates& digit_templates() {
    static const DigitTemplates templates = [] {
        DigitTemplates built;
        for (std::size_t index = 0; index < built.text.size(); ++index) {
            built.text[index] = decode_canvas(kTextDigitHex[index]);
        }
        for (std::size_t index = 0; index < built.beat_type.size(); ++index) {
            built.beat_type[index] = decode_canvas(kBeatTypeDigitHex[index]);
        }
        return built;
    }();
    return templates;
}

std::pair<std::optional<int>, double> match_text_canvas(
    const GlyphCanvas& canvas, const SkeletonThresholds& thresholds) {
    const DigitTemplates& templates = digit_templates();
    double best = 0.0;
    int best_digit = 0;
    for (std::size_t index = 0; index < templates.text.size(); ++index) {
        const double score = canvas_cosine(canvas, templates.text[index]);
        if (score > best) {
            best = score;
            best_digit = static_cast<int>(index);
        }
    }
    if (best >= thresholds.marks.text_digit_accept) {
        return {std::optional<int>(best_digit), best};
    }
    return {std::nullopt, best};
}

std::pair<std::optional<int>, double> match_beat_type_canvas(
    const GlyphCanvas& canvas, const SkeletonThresholds& thresholds) {
    const DigitTemplates& templates = digit_templates();
    const int labels[2] = {2, 4};
    double best = 0.0;
    int best_digit = 0;
    for (std::size_t index = 0; index < templates.beat_type.size(); ++index) {
        const double score = canvas_cosine(canvas, templates.beat_type[index]);
        if (score > best) {
            best = score;
            best_digit = labels[index];
        }
    }
    if (best >= thresholds.marks.beat_type_digit_accept) {
        return {std::optional<int>(best_digit), best};
    }
    return {std::nullopt, best};
}

std::pair<std::optional<int>, double> match_text_digit(
    const InkBand& band, const GlyphComponent& component,
    const SkeletonThresholds& thresholds) {
    return match_text_canvas(normalize_component(band, component), thresholds);
}

std::pair<std::optional<int>, double> match_beat_type_digit(
    const InkBand& band, const GlyphComponent& component,
    const SkeletonThresholds& thresholds) {
    return match_beat_type_canvas(normalize_component(band, component), thresholds);
}

std::vector<Stroke> glyph_strokes(const InkBand& band, const ColumnRun& run, double deg,
                                  const SkeletonThresholds& thresholds) {
    std::vector<Stroke> strokes;
    if (deg <= 0.0 || run.width() <= 0) {
        return strokes;
    }
    // 旧 v0 skeleton_printed.py::strokes：列投影峰值比例以上的列是竖笔候选，
    // 相邻若干 px 归为一笔，笔宽落在 thresholds.marks.stroke_* 带内才算数。
    std::vector<int> columns(static_cast<std::size_t>(run.width()), 0);
    int peak = 0;
    for (int offset = 0; offset < run.width(); ++offset) {
        const int column = run.x0 + offset;
        int count = 0;
        for (int row = 0; row < band.height; ++row) {
            if (band.at(column, row) != 0) {
                ++count;
            }
        }
        columns[static_cast<std::size_t>(offset)] = count;
        peak = std::max(peak, count);
    }
    if (peak <= 0) {
        return strokes;
    }
    std::vector<std::pair<int, int>> groups;
    int group_start = -1;
    int group_end = -1;
    for (int offset = 0; offset < run.width(); ++offset) {
        if (static_cast<double>(columns[static_cast<std::size_t>(offset)]) <
            thresholds.marks.stroke_peak_ratio * peak) {
            continue;
        }
        if (group_start < 0) {
            group_start = offset;
            group_end = offset;
        } else if (offset - group_end <= thresholds.marks.stroke_merge_px) {
            group_end = offset;
        } else {
            groups.emplace_back(group_start, group_end);
            group_start = offset;
            group_end = offset;
        }
    }
    if (group_start >= 0) {
        groups.emplace_back(group_start, group_end);
    }
    for (const auto& [start, end] : groups) {
        const double width = static_cast<double>(end - start + 1);
        if (width / deg < thresholds.marks.stroke_min_width_deg ||
            width / deg > thresholds.marks.stroke_max_width_deg) {
            continue;
        }
        int top = band.height;
        int bottom = -1;
        for (int row = 0; row < band.height; ++row) {
            for (int offset = start; offset <= end; ++offset) {
                if (band.at(run.x0 + offset, row) != 0) {
                    top = std::min(top, row);
                    bottom = std::max(bottom, row);
                    break;
                }
            }
        }
        if (bottom < top) {
            continue;
        }
        Stroke stroke;
        stroke.center_x = static_cast<float>(run.x0 + (start + end) / 2.0);
        stroke.top = top;
        stroke.bottom = bottom;
        stroke.width = static_cast<float>(width);
        strokes.push_back(stroke);
    }
    return strokes;
}

std::vector<AccidentalKind> stroke_kinds(const std::vector<Stroke>& strokes, double deg,
                                         const SkeletonThresholds& thresholds) {
    std::vector<AccidentalKind> kinds;
    if (deg <= 0.0) {
        return kinds;
    }
    // 旧 v0 skeleton_const.py 的 STROKE_* 判据：单笔=降号，双笔齐平=升号，双笔错位=还原号。
    std::size_t index = 0;
    while (index < strokes.size()) {
        const Stroke& first = strokes[index];
        const Stroke* second = index + 1 < strokes.size() ? &strokes[index + 1] : nullptr;
        if (second != nullptr &&
            (second->center_x - first.center_x) / deg <= thresholds.marks.stroke_pair_gap_deg) {
            const double top_offset =
                std::abs(static_cast<double>(first.top - second->top)) / deg;
            const double bottom_offset =
                std::abs(static_cast<double>(first.bottom - second->bottom)) / deg;
            if (top_offset <= thresholds.marks.stroke_align_tol_deg &&
                bottom_offset <= thresholds.marks.stroke_align_tol_deg) {
                kinds.push_back(AccidentalKind::kSharp);
                index += 2;
                continue;
            }
            if (std::max(top_offset, bottom_offset) >=
                thresholds.marks.stroke_offset_min_deg) {
                kinds.push_back(AccidentalKind::kNatural);
                index += 2;
                continue;
            }
        }
        kinds.push_back(AccidentalKind::kFlat);
        ++index;
    }
    return kinds;
}

// ---------------------------------------------------------------------------
// S3 结构记号：小节线分类、反复、xN、ending、导航候选
// ---------------------------------------------------------------------------

namespace {

// 小节线/反复/xN/ending/导航判据来自旧 v0 tab/bars.py 与 skeleton_const.py，按新 deg 尺度
// 沿用；可调阈值由 SkeletonThresholds.marks 提供（默认 = 旧常量）。
// 反复圆点行的纵向位置（第 1.5/2.5 五线间距行）是结构位置，不是可调尺度。
constexpr std::array<double, 2> kRepeatDotRowsDeg = {1.5, 2.5};

struct BarStroke {
    int x0{0};
    int x1{0};
    int thickness() const { return x1 - x0 + 1; }
};

struct BarCluster {
    std::vector<BarStroke> strokes;
    int left() const { return strokes.front().x0; }
    int right() const { return strokes.back().x1; }
    double center() const {
        return static_cast<double>(left() + right()) / 2.0;
    }
};

std::vector<BarStroke> bar_strokes(const Gray& gray, double cut, int y0, int y1, int x0, int x1,
                                   double min_coverage, const SkeletonThresholds& thresholds) {
    std::vector<BarStroke> strokes;
    const int top = std::clamp(y0, 0, gray.height);
    const int bottom = std::clamp(y1, 0, gray.height);
    const int left = std::clamp(x0, 0, gray.width);
    const int right = std::clamp(x1, 0, gray.width);
    const int height = bottom - top;
    if (height < 4 || right <= left) {
        return strokes;
    }
    std::vector<int> columns;
    columns.reserve(static_cast<std::size_t>(right - left));
    for (int x = left; x < right; ++x) {
        int dark = 0;
        for (int y = top; y < bottom; ++y) {
            if (static_cast<double>(gray.at(x, y)) < cut) {
                ++dark;
            }
        }
        if (static_cast<double>(dark) / static_cast<double>(height) >= min_coverage) {
            columns.push_back(x);
        }
    }
    std::size_t index = 0;
    while (index < columns.size()) {
        const int start = columns[index];
        int end = start;
        while (index + 1 < columns.size() &&
               columns[index + 1] - end <= thresholds.marks.bar_column_merge_px) {
            ++index;
            end = columns[index];
        }
        strokes.push_back({start, end});
        ++index;
    }
    return strokes;
}

std::vector<BarCluster> bar_clusters(std::vector<BarStroke> strokes, double deg,
                                     const SkeletonThresholds& thresholds) {
    std::vector<BarCluster> clusters;
    const double gap = thresholds.marks.repeat_gap_deg * deg;
    for (const BarStroke& stroke : strokes) {
        if (!clusters.empty() &&
            static_cast<double>(stroke.x0 - clusters.back().right()) <= gap) {
            clusters.back().strokes.push_back(stroke);
        } else {
            BarCluster cluster;
            cluster.strokes.push_back(stroke);
            clusters.push_back(std::move(cluster));
        }
    }
    return clusters;
}

int repeat_dots(const Gray& gray, double cut, double staff_top, double staff_bottom, int x0,
                int x1, double deg, const SkeletonThresholds& thresholds) {
    const int y0 = std::max(0, static_cast<int>(std::lround(staff_top)));
    const int y1 = std::min(gray.height, static_cast<int>(std::lround(staff_bottom)) + 1);
    const int left = std::max(0, x0);
    const int right = std::min(gray.width, x1);
    if (right - left < 2 || y1 - y0 < 4) {
        return 0;
    }
    const InkBand band = ink_band(gray, cut, left, y0, right, y1);
    const std::vector<GlyphComponent> components = glyph_components(band);
    const double max_side = thresholds.common.repeat_dot_max_deg * deg;
    const double tolerance = thresholds.marks.repeat_dot_row_tol_deg * deg;
    int dots = 0;
    for (const GlyphComponent& component : components) {
        if (component.width > max_side || component.height > max_side ||
            component.area < thresholds.common.repeat_dot_min_area) {
            continue;
        }
        const double center_y =
            static_cast<double>(band.origin_y) + component.y + component.height / 2.0;
        for (const double row_deg : kRepeatDotRowsDeg) {
            const double row = staff_top + row_deg * deg;
            if (std::abs(center_y - row) <= tolerance) {
                ++dots;
                break;
            }
        }
    }
    return dots;
}

BarlineKind classify_barline(const BarCluster& cluster, double deg, int dots_left,
                             int dots_right, const SkeletonThresholds& thresholds) {
    if (dots_left >= 2 && dots_right >= 2) {
        return BarlineKind::kRepeatBoth;
    }
    if (dots_right >= 2) {
        return BarlineKind::kRepeatStart;
    }
    if (dots_left >= 2) {
        return BarlineKind::kRepeatEnd;
    }
    if (cluster.strokes.size() >= 2) {
        bool thick = false;
        for (const BarStroke& stroke : cluster.strokes) {
            if (static_cast<double>(stroke.thickness()) / deg >=
                thresholds.marks.thick_line_deg) {
                thick = true;
                break;
            }
        }
        return thick ? BarlineKind::kFinal : BarlineKind::kDouble;
    }
    return BarlineKind::kSingle;
}

std::vector<GlyphComponent> text_glyphs(const InkBand& band, double deg,
                                        const SkeletonThresholds& thresholds) {
    std::vector<GlyphComponent> glyphs;
    const std::vector<GlyphComponent> components = glyph_components(band);
    for (const GlyphComponent& component : components) {
        const double height = static_cast<double>(component.height) / deg;
        if (height < thresholds.marks.text_glyph_min_height_deg ||
            height > thresholds.marks.text_glyph_max_height_deg) {
            continue;
        }
        const double width = static_cast<double>(component.width);
        if (width < thresholds.marks.text_glyph_min_aspect * component.height ||
            width > thresholds.marks.text_glyph_max_aspect * component.height) {
            continue;
        }
        if (static_cast<double>(component.area) <
            thresholds.marks.text_glyph_min_area_deg2 * deg * deg) {
            continue;
        }
        glyphs.push_back(component);
    }
    std::sort(glyphs.begin(), glyphs.end(),
              [](const GlyphComponent& a, const GlyphComponent& b) { return a.x < b.x; });
    return glyphs;
}

std::vector<std::vector<GlyphComponent>> tokenize(const std::vector<GlyphComponent>& glyphs,
                                                  double deg,
                                                  const SkeletonThresholds& thresholds) {
    std::vector<std::vector<GlyphComponent>> tokens;
    const double gap = thresholds.marks.text_token_gap_deg * deg;
    for (const GlyphComponent& glyph : glyphs) {
        if (!tokens.empty()) {
            const GlyphComponent& last = tokens.back().back();
            if (static_cast<double>(glyph.x - (last.x + last.width)) <= gap) {
                tokens.back().push_back(glyph);
                continue;
            }
        }
        tokens.emplace_back(1, glyph);
    }
    return tokens;
}

int box_containing(const std::vector<common::Rect>& boxes, int x) {
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        if (x >= boxes[index].x && x < boxes[index].x1()) {
            return static_cast<int>(index);
        }
    }
    if (!boxes.empty() && x >= boxes.back().x1()) {
        return static_cast<int>(boxes.size()) - 1;
    }
    return -1;
}

// volta 括号的两端要向下折一小段（"⎴" 形）；只满足"细长横条"的符梁没有对称的端点钩。
bool bracket_end_hooks(const InkBand& band, const GlyphComponent& component, double deg,
                       const SkeletonThresholds& thresholds) {
    const double min_drop = thresholds.marks.ending_hook_min_drop_deg * deg;
    const int width = std::max(
        2, static_cast<int>(std::lround(thresholds.marks.ending_hook_max_width_deg * deg)));
    auto end_drop = [&](int start_column, int step) {
        int bottom = -1;
        for (int offset = 0; offset <= width; ++offset) {
            const int column = start_column + step * offset;
            if (column < 0 || column >= band.width) {
                break;
            }
            for (int row = 0; row < band.height; ++row) {
                if (band.at(column, row) != 0) {
                    bottom = std::max(bottom, row);
                }
            }
        }
        return bottom >= 0 && static_cast<double>(bottom - component.y) >= min_drop;
    };
    return end_drop(component.x, 1) && end_drop(component.x + component.width - 1, -1);
}

// 读 xN 记号：token 形如 digits + x（kletka "4x"）或 x + digits。
bool read_times_token(const InkBand& band, const std::vector<GlyphComponent>& token,
                      int* times, const SkeletonThresholds& thresholds) {
    if (token.size() < 2) {
        return false;
    }
    struct DigitRead {
        bool ok{false};
        int value{0};
    };
    auto read_digit = [&](const GlyphComponent& glyph) {
        const auto [digit, score] = match_text_digit(band, glyph, thresholds);
        DigitRead read;
        read.ok = digit.has_value();
        read.value = digit.value_or(0);
        (void)score;
        return read;
    };
    // digits + x（末字形不是数字）
    {
        bool all_digits = true;
        int value = 0;
        for (std::size_t index = 0; index + 1 < token.size(); ++index) {
            const DigitRead read = read_digit(token[index]);
            if (!read.ok) {
                all_digits = false;
                break;
            }
            value = value * 10 + read.value;
        }
        const DigitRead last = read_digit(token.back());
        if (all_digits && !last.ok && value > 0) {
            *times = value;
            return true;
        }
    }
    // x + digits（首字形不是数字）
    {
        bool all_digits = true;
        int value = 0;
        for (std::size_t index = 1; index < token.size(); ++index) {
            const DigitRead read = read_digit(token[index]);
            if (!read.ok) {
                all_digits = false;
                break;
            }
            value = value * 10 + read.value;
        }
        const DigitRead first = read_digit(token.front());
        if (all_digits && !first.ok && value > 0) {
            *times = value;
            return true;
        }
    }
    return false;
}

}  // namespace

StructureMarks detect_structure_marks(const Gray& gray, const SystemCore& system,
                                      const std::vector<common::Rect>& boxes, double cut,
                                      const SkeletonThresholds& thresholds) {
    StructureMarks marks;
    if (gray.empty() || system.staff_lines.size() < 2 || system.deg <= 0.0f || boxes.empty()) {
        marks.warnings.push_back(
            {"structure_invalid", "system has no staff lines/deg/boxes", std::nullopt});
        return marks;
    }
    const double deg = system.deg;
    const double staff_top = system.staff_lines.front();
    const double staff_bottom = system.staff_lines.back();
    const int scan_x0 = boxes.front().x;
    const int scan_x1 = boxes.back().x1();
    const int band_y0 = static_cast<int>(std::lround(staff_top));
    const int band_y1 = static_cast<int>(std::lround(staff_bottom)) + 1;

    // 1) 全系统竖线 → 线簇；每个簇按与 box 右缘的位置关系归类为边界或内部记号。
    const std::vector<BarStroke> strokes = bar_strokes(
        gray, cut, band_y0, band_y1, scan_x0,
        scan_x1 + static_cast<int>(std::lround(deg)), thresholds.marks.bar_coverage,
        thresholds);
    std::vector<BarCluster> clusters = bar_clusters(strokes, deg, thresholds);
    std::vector<int> boundary_hit(boxes.size(), -1);
    std::vector<BarlineKind> boundary_kind(boxes.size(), BarlineKind::kSingle);
    std::vector<int> left_hit(boxes.size(), 0);
    std::vector<BarlineKind> left_kind(boxes.size(), BarlineKind::kSingle);
    for (const BarCluster& cluster : clusters) {
        const double center = cluster.center();
        int boundary = -1;
        for (std::size_t index = 0; index < boxes.size(); ++index) {
            if (std::abs(center - static_cast<double>(boxes[index].x1())) <=
                thresholds.marks.boundary_tol_deg * deg) {
                boundary = static_cast<int>(index);
                break;
            }
        }
        const int dots_left = repeat_dots(
            gray, cut, staff_top, staff_bottom,
            static_cast<int>(
                std::lround(cluster.left() - thresholds.marks.repeat_dot_reach_deg * deg)),
            cluster.left() - 1, deg, thresholds);
        const int dots_right = repeat_dots(
            gray, cut, staff_top, staff_bottom, cluster.right() + 1,
            static_cast<int>(
                std::lround(cluster.right() + thresholds.marks.repeat_dot_reach_deg * deg)),
            deg, thresholds);
        const BarlineKind kind =
            classify_barline(cluster, deg, dots_left, dots_right, thresholds);
        if (boundary >= 0) {
            if (kind == BarlineKind::kRepeatStart &&
                boundary + 1 < static_cast<int>(boxes.size())) {
                // 分格边界上的 |: 是**右侧格**的左缘（反复段首格）。记在左缘槽，
                // 不能与右格右边界共用槽位，否则会被同一格的普通小节线覆盖。
                left_hit[static_cast<std::size_t>(boundary) + 1] = 1;
                left_kind[static_cast<std::size_t>(boundary) + 1] = kind;
            } else if (kind == BarlineKind::kRepeatStart) {
                // 系统末边界上的 |: 属于下一系统首格；本系统没有该格，只 warning 不硬塞。
                marks.warnings.push_back(
                    {"repeat_start_at_system_end",
                     "repeat start barline at system end; owning measure is on the next system",
                     common::Rect{cluster.left(), band_y0, cluster.right() - cluster.left() + 1,
                                  band_y1 - band_y0}});
            } else {
                boundary_hit[static_cast<std::size_t>(boundary)] = 1;
                boundary_kind[static_cast<std::size_t>(boundary)] = kind;
            }
            continue;
        }
        // 不在任何 box 右缘：反复起始记号可能被 measure_split 当系统装饰丢掉（系统首个 |:），
        // 记在它所在的那一格左缘；没有圆点证据的孤立竖线是装饰，忽略。
        if (kind == BarlineKind::kRepeatStart || kind == BarlineKind::kRepeatBoth) {
            const int box = box_containing(boxes, static_cast<int>(std::lround(center)));
            if (box >= 0) {
                marks.barlines.push_back({box, kind, true});
            }
        }
    }
    for (std::size_t index = 0; index < boxes.size(); ++index) {
        if (left_hit[index] > 0) {
            marks.barlines.push_back({static_cast<int>(index), left_kind[index], true});
        }
        if (boundary_hit[index] > 0) {
            marks.barlines.push_back({static_cast<int>(index), boundary_kind[index], false});
        }
    }
    // 同一格的左缘记号排在右缘前（确定顺序；api 层再按 measure/side/kind 全局稳定排序）。
    std::sort(marks.barlines.begin(), marks.barlines.end(),
              [](const BarlineHit& a, const BarlineHit& b) {
                  if (a.box != b.box) {
                      return a.box < b.box;
                  }
                  if (a.left_edge != b.left_edge) {
                      return a.left_edge;
                  }
                  return static_cast<int>(a.kind) < static_cast<int>(b.kind);
              });

    // 2) 谱表上方文字带：xN 次数 / ending 括号与 pass / 导航候选
    //    文字带右端要盖过系统末条小节线：kletka 的 xN "4x" 印在末条小节线右侧约 1.5deg。
    const int text_y0 = static_cast<int>(
        std::lround(staff_top - thresholds.marks.text_band_up_deg * deg));
    const int text_y1 = static_cast<int>(
        std::lround(staff_top - thresholds.marks.text_band_gap_deg * deg));
    const int text_x1 =
        std::min(gray.width, scan_x1 + static_cast<int>(std::lround(3.0 * deg)));
    const InkBand text_band = ink_band(gray, cut, scan_x0, text_y0, text_x1, text_y1);
    const std::vector<GlyphComponent> glyphs = text_glyphs(text_band, deg, thresholds);
    const std::vector<std::vector<GlyphComponent>> tokens = tokenize(glyphs, deg, thresholds);
    const int last_box = static_cast<int>(boxes.size()) - 1;
    const int x_times_x0 = static_cast<int>(std::lround(
        static_cast<double>(boxes.back().x1()) - thresholds.marks.x_times_back_deg * deg));
    const int x_times_x1 = static_cast<int>(std::lround(
        static_cast<double>(boxes.back().x1()) + thresholds.marks.x_times_forward_deg * deg));

    // 先找反复终止格，xN 次数记在它上面（无终止格则记在系统末格）。
    int repeat_end_box = -1;
    for (const BarlineHit& hit : marks.barlines) {
        if (hit.kind == BarlineKind::kRepeatEnd || hit.kind == BarlineKind::kRepeatBoth) {
            repeat_end_box = hit.box;
        }
    }
    for (const std::vector<GlyphComponent>& token : tokens) {
        const int token_x0 = text_band.origin_x + token.front().x;
        const int token_x1 = text_band.origin_x + token.back().x + token.back().width;
        const int token_center = (token_x0 + token_x1) / 2;
        if (token_center < x_times_x0 || token_center > x_times_x1) {
            continue;
        }
        int times = 0;
        if (!read_times_token(text_band, token, &times, thresholds)) {
            // 读不出次数不产 warning：候选区（系统右端）可能只是印刷号/装饰，
            // P 语料上逐系统报会淹没真正的问题（Lead 2026-11-17 反馈）。
            continue;
        }
        const int times_box = repeat_end_box >= 0 ? repeat_end_box : last_box;
        marks.repeats.push_back({times_box, times});
        break;
    }

    // 3) ending/volta：必须同时有「细长水平括号 + 两端向下短钩 + 括号左上 pass 数字」三样
    //    证据才记 EndingHit。符梁/多小节休止粗条只满足其中一两条，因此宁可不报也不产假阳性；
    //    三样缺一就静默跳过（不产 warning），P 三曲上预期 0 条。
    const std::vector<GlyphComponent> above_components = glyph_components(text_band);
    for (const GlyphComponent& component : above_components) {
        const double width_deg = static_cast<double>(component.width) / deg;
        const double height_deg = static_cast<double>(component.height) / deg;
        if (width_deg < thresholds.marks.ending_bracket_min_width_deg ||
            height_deg > thresholds.marks.ending_bracket_max_height_deg ||
            component.width < thresholds.marks.ending_bracket_min_thin_ratio *
                                  std::max(1, component.height)) {
            continue;
        }
        const double center_y =
            static_cast<double>(text_band.origin_y) + component.y + component.height / 2.0;
        if (staff_top - center_y < thresholds.marks.ending_bracket_min_lift_deg * deg) {
            continue;   // 贴近谱线顶的细长横条是符梁，不是 volta 括号
        }
        const int left_x = text_band.origin_x + component.x;
        const int right_x = left_x + component.width - 1;
        const int from_box = box_containing(boxes, left_x);
        const int to_box = box_containing(boxes, right_x);
        if (from_box < 0 || to_box < 0 || to_box <= from_box) {
            continue;
        }
        if (!bracket_end_hooks(text_band, component, deg, thresholds)) {
            continue;
        }
        int pass = 0;
        const int pass_x0 = left_x;
        const int pass_x1 = left_x + static_cast<int>(
                                         std::lround(thresholds.marks.ending_pass_search_deg *
                                                     deg));
        for (const GlyphComponent& glyph : glyphs) {
            const int glyph_x0 = text_band.origin_x + glyph.x;
            const int glyph_x1 = glyph_x0 + glyph.width;
            if (glyph_x1 <= pass_x0 || glyph_x0 >= pass_x1) {
                continue;
            }
            if (static_cast<double>(glyph.height) / deg < 0.5) {
                continue;
            }
            const auto [digit, score] = match_text_digit(text_band, glyph, thresholds);
            (void)score;
            if (digit.has_value()) {
                pass = digit.value();
                break;
            }
        }
        if (pass == 0) {
            continue;   // 括号 + 钩有了但 pass 读不出：不猜、不产 ending
        }
        marks.endings.push_back({from_box, to_box, pass});
    }

    // 4) 导航记号（P1）：只报候选 warning，不硬猜。
    //    Segno/Coda 形状模板与 Fine/D.C./D.S. 文字模板在本轮语料（P 三曲）里没有样本，
    //    为守住"零假阳性"，检测器只记录候选并给 warning；命中模板后才能升级为 NavigationHit。
    for (const std::vector<GlyphComponent>& token : tokens) {
        if (token.size() < static_cast<std::size_t>(thresholds.marks.navigation_min_glyphs)) {
            continue;
        }
        const int token_x0 = text_band.origin_x + token.front().x;
        const int token_x1 = text_band.origin_x + token.back().x + token.back().width;
        if (static_cast<double>(token_x1 - token_x0) / deg <
            thresholds.marks.navigation_min_width_deg) {
            continue;
        }
        bool near_box_anchor = false;
        for (const common::Rect& box : boxes) {
            if (std::abs(token_x0 - box.x) <=
                thresholds.marks.printed_anchor_exclude_deg * deg) {
                near_box_anchor = true;
                break;
            }
        }
        if (near_box_anchor) {
            continue;
        }
        marks.warnings.push_back({"navigation_candidate",
                                  "text token above staff is not a known navigation glyph; "
                                  "no template match, recorded as warning only",
                                  common::Rect{token_x0, text_band.origin_y,
                                               token_x1 - token_x0, text_band.height}});
    }
    return marks;
}

}  // namespace aiaomr::skeleton::detail
