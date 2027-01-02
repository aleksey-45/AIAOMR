#include "common.hpp"

#include "aiaomr/common/glyph_match/glyph_match.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

// S3 谱带证据提取与几何辅助：墨迹掩码（抹谱线）、连通域、列 run、竖笔/调号笔画，
// 谱表上方文字带的字形筛选/token 切分/格框定位，以及印刷小号数字模板。
// 拍号数字模板在 timesig_digits.cpp。

namespace aiaomr::skeleton::detail {

double glyph_squared_norm(const GlyphCanvas& canvas) {
    double norm = 0.0;
    for (const float value : canvas.values) {
        norm += static_cast<double>(value) * value;
    }
    return norm;
}

double glyph_cosine(const GlyphCanvas& a, double norm_a, const GlyphCanvas& b, double norm_b) {
    if (!(norm_a > 0.0) || !(norm_b > 0.0)) {
        return 0.0;
    }
    double dot = 0.0;
    for (std::size_t index = 0; index < a.values.size(); ++index) {
        dot += static_cast<double>(a.values[index]) * b.values[index];
    }
    return dot / (std::sqrt(norm_a) * std::sqrt(norm_b));
}

// S3 印刷小号数字模板（旧 v0 的 16x24 二值掩码 + 归一化/余弦匹配）；拍号数字见 timesig_digits。
// 数据来自 common/glyph_match（text_digit_templates()），只依赖画布与模板，不依赖页面几何。
namespace {

constexpr int kGlyphCanvasWidth = GlyphCanvas::kWidth;
constexpr int kGlyphCanvasHeight = GlyphCanvas::kHeight;
// 旧 v0 tab/glyphs.py：归一化画布 16x24、高斯 sigma 0.8、bit 阈值 0.30。
constexpr double kTemplateBlurSigma = 0.8;

// 印刷小号数字模板数据来自 common/glyph_match/digit_templates.cpp（经 text_digit_templates()
// 暴露；16x24 二值掩码按行打包成 hex）。
// 拍号数字模板已迁到 system/timesig_digits（产品空间 BLSME 库，无旧模板 fallback）。
// 旧 v0 skeleton_const.py 的 TEXT_DIGIT_ACCEPT 改为 thresholds.marks.text_digit_accept（0.75）。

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

} // namespace

GlyphCanvas decode_canvas(const common::GlyphTemplate& glyph) {
    GlyphCanvas canvas;
    const std::vector<float> decoded = common::decode_glyph_template(glyph);
    for (std::size_t index = 0; index < canvas.values.size() && index < decoded.size(); ++index) {
        canvas.values[index] = decoded[index];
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
    return normalize_mask(
        component_bits(band, component.x, component.y, component.width, component.height),
        component.width, component.height);
}

const DigitTemplates& digit_templates() {
    static const DigitTemplates templates = [] {
        DigitTemplates built;
        for (std::size_t index = 0; index < built.text.size(); ++index) {
            built.text[index] = decode_canvas(common::glyph_match::text_digit_templates()[index]);
            built.text_norm[index] = glyph_squared_norm(built.text[index]);
        }
        return built;
    }();
    return templates;
}

std::pair<std::optional<int>, double> match_text_canvas(const GlyphCanvas& canvas,
                                                        const SkeletonThresholds& thresholds) {
    const DigitTemplates& templates = digit_templates();
    const double canvas_norm = glyph_squared_norm(canvas);
    double best = 0.0;
    int best_digit = 0;
    for (std::size_t index = 0; index < templates.text.size(); ++index) {
        const double score =
            glyph_cosine(canvas, canvas_norm, templates.text[index], templates.text_norm[index]);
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

std::pair<std::optional<int>, double> match_text_digit(const InkBand& band,
                                                       const GlyphComponent& component,
                                                       const SkeletonThresholds& thresholds) {
    return match_text_canvas(normalize_component(band, component), thresholds);
}

std::vector<GlyphComponent> glyph_components(const InkBand& band) {
    std::vector<GlyphComponent> components;
    if (band.empty()) {
        return components;
    }
    cv::Mat mask(band.height, band.width, CV_8UC1);
    if (!band.line_rows.empty()) {
        // 预计算行掩码：线带行整行清零，其余行直接复制 band.bits（0/1）。
        for (int row = 0; row < band.height; ++row) {
            uchar* target = mask.ptr<uchar>(row);
            if (band.line_rows[static_cast<std::size_t>(row)] != 0) {
                std::memset(target, 0, static_cast<std::size_t>(band.width));
            } else {
                std::memcpy(target, band.bits.data() + static_cast<std::size_t>(row) * band.width,
                            static_cast<std::size_t>(band.width));
            }
        }
    } else {
        for (int row = 0; row < band.height; ++row) {
            for (int column = 0; column < band.width; ++column) {
                mask.at<uchar>(row, column) = band.at_without_line_rows(column, row) != 0 ? 1 : 0;
            }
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

std::vector<ColumnRun> column_runs(const InkBand& band, int min_width, int strict_from_x) {
    std::vector<ColumnRun> runs;
    if (band.empty()) {
        return runs;
    }
    std::vector<int> ink_columns;
    ink_columns.reserve(static_cast<std::size_t>(band.width));
    if (!band.line_rows.empty()) {
        const uint8_t* bits = band.bits.data();
        // 严格口径（strict_from_x 起）：单行且紧邻谱线的墨是抗锯齿 halo，不算列连通；
        // 但仅当它与“多行墨柱/非贴线墨柱”相邻时才保留——1px 的 glyph 间 halo 缝不拆
        // 真实调号簇（簇可再按 ♯ 竖笔对分解），而跨大空隙的 halo 桥必须断开，否则
        // key 与拍号粘成宽块（1b/K?）。state: 0 无墨、1 仅 halo、2 core。
        std::vector<uint8_t> strict_state(static_cast<std::size_t>(band.width), 0);
        if (strict_from_x >= 0) {
            for (int column = strict_from_x; column < band.width; ++column) {
                int ink_rows = 0;
                bool non_adjacent_ink = false;
                for (int row = 0; row < band.height; ++row) {
                    if (band.line_rows[static_cast<std::size_t>(row)] != 0 ||
                        bits[static_cast<std::size_t>(row) * band.width +
                             static_cast<std::size_t>(column)] == 0) {
                        continue;
                    }
                    ++ink_rows;
                    const bool adjacent_to_line =
                        (row > 0 && band.line_rows[static_cast<std::size_t>(row - 1)] != 0) ||
                        (row + 1 < band.height &&
                         band.line_rows[static_cast<std::size_t>(row + 1)] != 0);
                    if (!adjacent_to_line) {
                        non_adjacent_ink = true;
                    }
                }
                if (ink_rows >= 2 || non_adjacent_ink) {
                    strict_state[static_cast<std::size_t>(column)] = 2;
                } else if (ink_rows == 1) {
                    strict_state[static_cast<std::size_t>(column)] = 1;
                }
            }
        }
        for (int column = 0; column < band.width; ++column) {
            if (strict_from_x >= 0 && column >= strict_from_x) {
                const uint8_t state = strict_state[static_cast<std::size_t>(column)];
                if (state == 2) {
                    ink_columns.push_back(column);
                } else if (state == 1) {
                    const bool touches_core =
                        (column > 0 && (column - 1 < strict_from_x ||
                                        strict_state[static_cast<std::size_t>(column - 1)] == 2)) ||
                        (column + 1 < band.width &&
                         strict_state[static_cast<std::size_t>(column + 1)] == 2);
                    if (touches_core) {
                        ink_columns.push_back(column);
                    }
                }
                continue;
            }
            for (int row = 0; row < band.height; ++row) {
                if (band.line_rows[static_cast<std::size_t>(row)] == 0 &&
                    bits[static_cast<std::size_t>(row) * band.width +
                         static_cast<std::size_t>(column)] != 0) {
                    ink_columns.push_back(column);
                    break;
                }
            }
        }
    } else {
        for (int column = 0; column < band.width; ++column) {
            for (int row = 0; row < band.height; ++row) {
                if (band.at_without_line_rows(column, row) != 0) {
                    ink_columns.push_back(column);
                    break;
                }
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
                if (band.at_without_line_rows(column, row) != 0) {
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
            if (band.at_without_line_rows(column, row) != 0) {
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
        } else if (offset - group_end <=
                   std::max(
                       1, static_cast<int>(std::lround(thresholds.marks.stroke_merge_deg * deg)))) {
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
                if (band.at_without_line_rows(run.x0 + offset, row) != 0) {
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
    // 调号只有 ♭/♯：单笔=降号，双笔上下齐平=升号。错位双笔不可能是调号（调号没有 ♮），
    // 多半是两个相邻调号字形被误配，按单笔处理、第二个笔下一轮再判。
    std::size_t index = 0;
    while (index < strokes.size()) {
        const Stroke& first = strokes[index];
        const Stroke* second = index + 1 < strokes.size() ? &strokes[index + 1] : nullptr;
        if (second != nullptr &&
            (second->center_x - first.center_x) / deg <= thresholds.marks.stroke_pair_gap_deg) {
            const double top_offset = std::abs(static_cast<double>(first.top - second->top)) / deg;
            const double bottom_offset =
                std::abs(static_cast<double>(first.bottom - second->bottom)) / deg;
            if (top_offset <= thresholds.marks.stroke_align_tol_deg &&
                bottom_offset <= thresholds.marks.stroke_align_tol_deg) {
                kinds.push_back(AccidentalKind::kSharp);
                index += 2;
                continue;
            }
        }
        kinds.push_back(AccidentalKind::kFlat);
        ++index;
    }
    return kinds;
}

std::vector<GlyphComponent> filter_text_glyphs(const std::vector<GlyphComponent>& components,
                                               double deg, const SkeletonThresholds& thresholds) {
    std::vector<GlyphComponent> glyphs;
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

std::vector<GlyphComponent> text_glyphs(const InkBand& band, double deg,
                                        const SkeletonThresholds& thresholds) {
    return filter_text_glyphs(glyph_components(band), deg, thresholds);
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

} // namespace aiaomr::skeleton::detail
