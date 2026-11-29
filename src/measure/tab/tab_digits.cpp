#include "tab_digits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>
#include "tab_glyphs.hpp"

// M3-TAB：TAB 数字块扫描。参考旧 v0 archive/.../locate/tab/{digit_scan,digit_read,slides}.py，
// 判据按新页实测复核（P 页 TAB 弦距实测 30/35/53 px，V/hanabi 视频帧实测 26 px）。要点：
//   - 坐标/单位归一化：输入是裁片像素坐标；所有长度阈值以 TAB 弦距为单位（见 api.hpp 文件头），
//     不写死 P 页 px；输出证据框是裁片像素，列 x_ratio 由 api 层按 中心/裁片宽 换算；
//   - 不抹弦线：这些谱的弦线在数字处断开，数字是独立连通域，只按形状剔除线/小节线/谱号碎块；
//   - 尺寸/面积/弦线距离阈值都以 TAB 弦距为单位，从 MeasureThresholds 读取；video_scale=true
//     （V 视频截图）时用本文件顶部的 V 实测常量覆盖字号带/括号带，并在 tab_glyphs 追加 V 软模板；
//   - 滑弦斜线按"同弦中位高 × 0.82、宽 ≥ 高 × 0.90"剔除（config 的 slide_* 比值）；
//   - 同弦相邻字形（间隙 ≤ glyph_gap_deg）合并成块，最多 max_glyphs 个；括号 `(3)` 剥离并标 tied；
//   - 块中心离最近弦线 > string_center_max_deg 或分类不可读 → 块带原因码，不猜。

namespace aiaomr::measure::detail {
namespace {

constexpr int kMinGraySpan = 8;

// 块/整格原因码（报告、overlay、annotations 共用同一份字符串）。
constexpr const char* kReasonTooManyGlyphs = "too_many_glyphs";
constexpr const char* kReasonStringUnknown = "string_unknown";
constexpr const char* kReasonStringOutOfRange = "string_out_of_range";
constexpr const char* kReasonGlyphUnreadable = "glyph_unreadable";
constexpr const char* kReasonLeadingZero = "leading_zero";
constexpr const char* kReasonMissingLines = "missing_tab_lines";
constexpr const char* kReasonSpacingInvalid = "tab_spacing_invalid";
constexpr const char* kReasonBandTooSmall = "tab_band_too_small";
constexpr const char* kReasonBlankCrop = "blank_crop";

struct Component {
    int x{0};      // 外接框（band 内坐标）
    int y{0};
    int width{0};
    int height{0};
    int area{0};
};

// 连通域 + 像素标签图；标签图用于精确取某个连通域的掩码（外接框内可能混入别的墨迹）。
struct ComponentMap {
    std::vector<Component> components;
    std::vector<int> labels;
    int width{0};
    int height{0};
};

uint8_t gray_of(const common::Image& image, int x, int y) {
    const uint8_t* pixel = image.pixel(x, y);
    if (image.channels == 1) {
        return pixel[0];
    }
    // 3 通道：亮度用整数平均（裁片墨/纸是中性色，三通道近似相等；整数保证确定性）。
    return static_cast<uint8_t>((static_cast<int>(pixel[0]) + static_cast<int>(pixel[1]) +
                                 static_cast<int>(pixel[2])) /
                                3);
}

// 8 连通域：band 内二值墨迹标记成组件；行优先扫描，确定性。
ComponentMap components_of(const std::vector<uint8_t>& ink, int width, int height) {
    ComponentMap map;
    map.width = width;
    map.height = height;
    map.labels.assign(static_cast<std::size_t>(width) * height, -1);
    std::vector<int> stack;
    stack.reserve(4096);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t index = static_cast<std::size_t>(y) * width + x;
            if (ink[index] == 0 || map.labels[index] >= 0) {
                continue;
            }
            const int label = static_cast<int>(map.components.size());
            Component component;
            component.x = x;
            component.y = y;
            map.labels[index] = label;
            stack.clear();
            stack.push_back(static_cast<int>(index));
            while (!stack.empty()) {
                const int current = stack.back();
                stack.pop_back();
                const int cx = current % width;
                const int cy = current / width;
                ++component.area;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = cy + dy;
                    if (ny < 0 || ny >= height) {
                        continue;
                    }
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = cx + dx;
                        if (nx < 0 || nx >= width) {
                            continue;
                        }
                        const std::size_t next = static_cast<std::size_t>(ny) * width + nx;
                        if (ink[next] == 0 || map.labels[next] >= 0) {
                            continue;
                        }
                        map.labels[next] = label;
                        stack.push_back(static_cast<int>(next));
                    }
                }
            }
            map.components.push_back(component);
        }
    }
    // BFS 顺序不定，bbox 再扫一遍 label 图统一求。
    for (Component& component : map.components) {
        component.x = std::numeric_limits<int>::max();
        component.y = std::numeric_limits<int>::max();
        component.width = 0;
        component.height = 0;
        component.area = 0;
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int label = map.labels[static_cast<std::size_t>(y) * width + x];
            if (label < 0) {
                continue;
            }
            Component& component = map.components[static_cast<std::size_t>(label)];
            component.x = std::min(component.x, x);
            component.y = std::min(component.y, y);
            component.width = std::max(component.width, x + 1);
            component.height = std::max(component.height, y + 1);
            ++component.area;
        }
    }
    for (Component& component : map.components) {
        component.width -= component.x;
        component.height -= component.y;
    }
    return map;
}

std::vector<uint8_t> component_mask(const ComponentMap& map, int label, int x, int y, int width,
                                    int height) {
    std::vector<uint8_t> mask(static_cast<std::size_t>(width) * height, 0);
    for (int dy = 0; dy < height; ++dy) {
        for (int dx = 0; dx < width; ++dx) {
            const std::size_t index = static_cast<std::size_t>(y + dy) * map.width + x + dx;
            if (map.labels[index] == label) {
                mask[static_cast<std::size_t>(dy) * width + dx] = 1;
            }
        }
    }
    return mask;
}

int nearest_line(const std::vector<float>& tab_lines, double center_y, double max_distance) {
    int best = -1;
    double best_distance = 0.0;
    for (std::size_t index = 0; index < tab_lines.size(); ++index) {
        const double current = std::abs(static_cast<double>(tab_lines[index]) - center_y);
        if (best < 0 || current < best_distance) {
            best = static_cast<int>(index);
            best_distance = current;
        }
    }
    if (best < 0 || best_distance > max_distance) {
        return -1;
    }
    return best;
}

double median_int(std::vector<int> values) {
    if (values.empty()) {
        return 0.0;
    }
    const std::size_t middle = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(middle),
                     values.end());
    return static_cast<double>(values[middle]);
}


struct Candidate {
    int x{0};      // 裁片坐标
    int y{0};
    int width{0};
    int height{0};
    int line{-1};  // 0 = 最上面那根 TAB 弦；-1 = 没落到弦上
    int label{-1}; // 连通域编号（同一块内不会重复）
    bool paren{false};
    std::vector<uint8_t> mask;
    bool x_like{false};  // 宽高超出数字带但可能是闷音 X（X 比数字更宽更高）
};

common::Rect union_rect(const common::Rect& left, const common::Rect& right) {
    const int x = std::min(left.x, right.x);
    const int y = std::min(left.y, right.y);
    const int x1 = std::max(left.x1(), right.x1());
    const int y1 = std::max(left.y1(), right.y1());
    return common::Rect{x, y, x1 - x, y1 - y};
}

int line_sort_key(const Candidate& candidate) {
    return candidate.line < 0 ? std::numeric_limits<int>::max() : candidate.line;
}

}  // namespace

TabScan scan_tab_digits(const common::Image& image, const std::vector<float>& tab_lines,
                        const MeasureContext& context, const ReadOptions& options) {
    TabScan scan;
    if (image.empty() || tab_lines.size() < 2) {
        scan.reason = tab_lines.size() < 2 ? kReasonMissingLines : kReasonBandTooSmall;
        return scan;
    }
    const int width = image.width;
    const int height = image.height;

    // 弦距：TAB 相邻弦线的中位间距（px）。P 页 TAB 弦距约 1.4–1.5 倍五线谱 deg。
    std::vector<double> spacings;
    spacings.reserve(tab_lines.size() - 1);
    for (std::size_t index = 1; index < tab_lines.size(); ++index) {
        spacings.push_back(static_cast<double>(tab_lines[index]) -
                           static_cast<double>(tab_lines[index - 1]));
    }
    std::sort(spacings.begin(), spacings.end());
    const double spacing = spacings[spacings.size() / 2];
    if (spacing <= 1.0) {
        scan.reason = kReasonSpacingInvalid;
        return scan;
    }
    scan.spacing = spacing;

    const MeasureThresholds::TabDigits& digits = options.thresholds.tab_digits;
    // video_scale 现在只影响成像域部分（V 软模板/字形粗细，见 tab_glyphs）；字号带/括号
    // 判据已统一为 spacing/字形高度比例（M3）。
    const bool video_scale = context.video_scale;
    const double band_pad = digits.band_pad_deg * spacing;
    const int band_top = std::max(
        0, static_cast<int>(std::lround(static_cast<double>(tab_lines.front()) - band_pad)));
    const int band_bottom =
        std::min(height, static_cast<int>(std::lround(static_cast<double>(tab_lines.back()) +
                                                       band_pad)) +
                             1);
    if (band_bottom - band_top < 3) {
        scan.reason = kReasonBandTooSmall;
        return scan;
    }

    // 裁片自身二值化：阈值取 (min+max)/2（裁片一定同时有纸色和墨色，中点切分自足）。
    int minimum = 255;
    int maximum = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const int value = gray_of(image, x, y);
            minimum = std::min(minimum, value);
            maximum = std::max(maximum, value);
        }
    }
    if (maximum - minimum < kMinGraySpan) {
        scan.reason = kReasonBlankCrop;
        return scan;
    }
    const int cut = (minimum + maximum) / 2;
    const int band_height = band_bottom - band_top;
    std::vector<uint8_t> ink(static_cast<std::size_t>(width) * band_height, 0);
    for (int y = 0; y < band_height; ++y) {
        for (int x = 0; x < width; ++x) {
            ink[static_cast<std::size_t>(y) * width + x] =
                gray_of(image, x, band_top + y) < cut ? 1 : 0;
        }
    }
    const ComponentMap map = components_of(ink, width, band_height);

    const MeasureThresholds& thresholds = options.thresholds;
    // 尺寸带 P/V 共用：P 口径的 deg 字段本身就是“TAB 弦距的倍数”，不再按类换另一套绝对
    // 表（video_* 仅作为 deprecated 成像域包络保留解析，不参与几何判定）。块宽/字形高
    // 再加一条无量纲 aspect 带：单字≈0.6–0.75、两位粘连块可到 ~1.5，过宽/过细残片挡掉。
    const double min_width = digits.block_width_min_deg * spacing;
    const double max_width = digits.block_width_max_deg * spacing;
    const double min_height = digits.block_height_min_deg * spacing;
    const double max_height = digits.block_height_max_deg * spacing;
    const double min_area = digits.block_min_area_deg2 * spacing * spacing;
    const double max_line_distance = digits.string_center_max_deg * spacing;
    constexpr double kBlockAspectMin = 0.20;
    constexpr double kBlockAspectMax = 1.60;

    std::vector<Candidate> candidates;
    candidates.reserve(map.components.size());
    for (std::size_t index = 0; index < map.components.size(); ++index) {
        const Component& component = map.components[index];
        const double glyph_aspect =
            component.height > 0 ? static_cast<double>(component.width) / component.height : 0.0;
        const bool glyph_shaped = static_cast<double>(component.width) >= min_width &&
                                  static_cast<double>(component.width) <= max_width &&
                                  static_cast<double>(component.height) >= min_height &&
                                  static_cast<double>(component.height) <= max_height &&
                                  glyph_aspect >= kBlockAspectMin &&
                                  glyph_aspect <= kBlockAspectMax &&
                                  static_cast<double>(component.area) >= min_area;
        const bool paren = is_paren_shaped(component.width, component.height, spacing,
                                           video_scale, thresholds);
        // 闷音 X 比数字更宽更高（实测约 1.0x1.1 弦距），单独给一条候选带；
        // 宽扁的波浪线/连音线仍被宽高比与上限挡掉。
        const bool x_shaped =
            !glyph_shaped && !paren &&
            is_mute_candidate(component.width, component.height, component.area, spacing,
                              min_area);
        if (!glyph_shaped && !paren && !x_shaped) {
            continue;
        }
        Candidate candidate;
        candidate.x = component.x;
        candidate.y = band_top + component.y;
        candidate.width = component.width;
        candidate.height = component.height;
        candidate.label = static_cast<int>(index);
        candidate.paren = paren;
        candidate.x_like = x_shaped;
        const double center_y = static_cast<double>(candidate.y) + candidate.height / 2.0;
        candidate.line = nearest_line(tab_lines, center_y, max_line_distance);
        candidate.mask = component_mask(map, static_cast<int>(index), component.x, component.y,
                                        component.width, component.height);
        candidates.push_back(std::move(candidate));
    }

    // 滑弦斜线剔除：同弦内比中位高明显矮、且宽不小于高的是 `/`、`\`，不是品数。
    {
        std::vector<std::vector<int>> heights_by_line(tab_lines.size());
        for (const Candidate& candidate : candidates) {
            if (candidate.line >= 0 && !candidate.paren) {
                heights_by_line[static_cast<std::size_t>(candidate.line)].push_back(
                    candidate.height);
            }
        }
        std::vector<double> medians(heights_by_line.size(), 0.0);
        for (std::size_t line = 0; line < heights_by_line.size(); ++line) {
            medians[line] = median_int(heights_by_line[line]);
        }
        std::vector<Candidate> kept;
        kept.reserve(candidates.size());
        for (Candidate& candidate : candidates) {
            if (candidate.line >= 0 && !candidate.paren) {
                const double median = medians[static_cast<std::size_t>(candidate.line)];
                if (median > 0.0 && static_cast<double>(candidate.height) <
                                        digits.slide_height_ratio * median &&
                    static_cast<double>(candidate.width) >=
                        digits.slide_width_ratio *
                            static_cast<double>(std::max(1, candidate.height))) {
                    continue;
                }
            }
            kept.push_back(std::move(candidate));
        }
        candidates = std::move(kept);
    }

    // 按（弦线, x）排序后，把同弦、间隙 ≤ glyph_gap_deg 的相邻字形并成块。
    std::vector<Candidate*> ordered;
    ordered.reserve(candidates.size());
    for (Candidate& candidate : candidates) {
        ordered.push_back(&candidate);
    }
    std::sort(ordered.begin(), ordered.end(), [](const Candidate* left, const Candidate* right) {
        const int left_line = line_sort_key(*left);
        const int right_line = line_sort_key(*right);
        if (left_line != right_line) {
            return left_line < right_line;
        }
        return left->x < right->x;
    });
    std::vector<std::vector<Candidate*>> groups;
    const double merge_gap = digits.glyph_gap_deg * spacing;
    for (Candidate* candidate : ordered) {
        if (!groups.empty()) {
            Candidate* previous = groups.back().back();
            const bool same_line = candidate->line >= 0 && candidate->line == previous->line;
            const double gap = static_cast<double>(candidate->x) -
                               static_cast<double>(previous->x + previous->width);
            // X 候选（闷音/波浪线）不并进数字块：X 必须单独分类，波浪线也不应污染数字块。
            if (same_line && gap <= merge_gap && !candidate->x_like && !previous->x_like) {
                groups.back().push_back(candidate);
                continue;
            }
        }
        groups.push_back({candidate});
    }

    GlyphClassifier classifier(options.thresholds.glyphs.template_width,
                               options.thresholds.glyphs.template_height, video_scale);
    scan.blocks.reserve(groups.size());
    for (std::vector<Candidate*>& items : groups) {
        // 块外接框按整组算（含括号，review 时能看清 `(3)` 的范围）。
        TabBlock block;
        bool first_box = true;
        for (const Candidate* candidate : items) {
            const common::Rect box{candidate->x, candidate->y, candidate->width,
                                   candidate->height};
            block.box = first_box ? box : union_rect(block.box, box);
            first_box = false;
        }
        bool tied = false;
        // 括号只从两端剥离；剥离后括号不计入品数字形数。
        while (items.size() >= 2 && items.front()->paren) {
            tied = true;
            items.erase(items.begin());
        }
        while (items.size() >= 2 && items.back()->paren) {
            tied = true;
            items.pop_back();
        }
        block.tied = tied;
        if (items.empty() ||
            std::all_of(items.begin(), items.end(),
                        [](const Candidate* candidate) { return candidate->paren; })) {
            continue;  // 孤立括号：不是 onset
        }
        for (const Candidate* candidate : items) {
            block.glyph_boxes.push_back(
                common::Rect{candidate->x, candidate->y, candidate->width, candidate->height});
        }
        block.tab_line_index = items.front()->line;
        if (block.tab_line_index >= 0) {
            block.string = context.strings - block.tab_line_index;
        }
        const bool has_x_like =
            std::any_of(items.begin(), items.end(),
                        [](const Candidate* candidate) { return candidate->x_like; });
        if (static_cast<int>(items.size()) > digits.max_glyphs) {
            block.reason = kReasonTooManyGlyphs;
        } else if (block.tab_line_index < 0) {
            block.reason = kReasonStringUnknown;
        } else if (block.string < 1 || block.string > context.strings) {
            block.reason = kReasonStringOutOfRange;
        } else {
            std::string text;
            double min_score = 1.0;
            bool all_read = true;
            bool mute_glyph = false;
            for (const Candidate* candidate : items) {
                const GlyphMatch match = classifier.classify(
                    candidate->mask, candidate->width, candidate->height,
                    options.thresholds.glyphs.accept_min, options.thresholds.glyphs.margin_min,
                    true);
                // 组内中部残留的括号不是品数字形：整块不猜（两端括号已在上面剥离）。
                if (!match.accepted || candidate->paren) {
                    all_read = false;
                    break;
                }
                if (match.digit == kMuteLabel) {
                    // 闷音 X 只能单独成块；X 与品数混组不猜。
                    if (items.size() != 1 || !text.empty()) {
                        all_read = false;
                        break;
                    }
                    mute_glyph = true;
                    min_score = std::min(min_score, match.score);
                    continue;
                }
                if (mute_glyph) {
                    all_read = false;
                    break;
                }
                text.push_back(static_cast<char>('0' + match.digit));
                min_score = std::min(min_score, match.score);
            }
            if (mute_glyph && all_read && text.empty()) {
                block.readable = true;
                block.mute = true;
                block.value = 0;   // 闷音不是品数：mute=true + 0，不参与音高计算
                block.confidence = min_score;
            } else if (!all_read || text.empty()) {
                block.reason = kReasonGlyphUnreadable;
            } else if (text.size() > 1 && text.front() == '0') {
                block.reason = kReasonLeadingZero;
            } else {
                block.readable = true;
                block.value = std::stoi(text);
                block.confidence = min_score;
            }
        }
        if (has_x_like && !block.readable) {
            continue;  // X 候选带的误检（波浪线等）不入 evidence，避免噪声
        }
        scan.blocks.push_back(std::move(block));
    }

    // 输出按（块中心 x, string, reason）升序：与连通域扫描顺序解耦，保证两跑一致。
    std::sort(scan.blocks.begin(), scan.blocks.end(),
              [](const TabBlock& left, const TabBlock& right) {
                  const int left_center = left.box.x * 2 + left.box.width;
                  const int right_center = right.box.x * 2 + right.box.width;
                  if (left_center != right_center) {
                      return left_center < right_center;
                  }
                  if (left.string != right.string) {
                      return left.string < right.string;
                  }
                  return left.reason < right.reason;
              });
    return scan;
}

}  // namespace aiaomr::measure::detail
