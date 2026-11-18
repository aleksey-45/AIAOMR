#include "internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

// S7 review 渲染：平铺输出，不建 stage 子目录。
// 文件：page_XXX.systems.png、page_XXX.measures.png、systems_contact.png、
// measures_contact.png、annotations.skeleton.json（JSON 是图的可视化来源，图不是唯一真相）。
//
// 固定配色（与 docs/spec/manual_review_spec.md §1.4、skeleton 计划 §6.5 对齐；
// 颜色只是辅助，文字标签才是主证据）：
//   系统带 system      #2E7D32 绿   实线框
//   小节框 measure     #40A9FF 蓝   实线框
//   header 排除区      #F28C28 橙   实线框
//   warning            #FF3B30 红   虚线框
//   barline/repeat     #C62828 红   粗线/标签
//   ending/volta       #7B61FF 紫   括线
//   navigation         #00E5FF 青   标签
//   multirest          #FFD400 黄   虚线框 + xN 标签
//   印刷小节号 printed  #FFD400 黄   标签
//
// M2 阶段 result 里暂时没有置信度字段，annotations 的 confidence 固定写 null，不伪造；
// marks（meta.barlines/repeat_counts/endings/navigations/multi_rests）为空时自然没有对应
// overlay，不报错；有值时按“记号所属显示格的小节框”推算位置（barline 画在该格右边界，
// repeat/ending/nav 画在该格上方/顶部），这是 M2 的清晰 hook，等 S3 给出像素位置后替换。

namespace aiaomr::skeleton::detail {
namespace {

namespace fs = std::filesystem;

constexpr std::string_view kColorSystem = "#2E7D32";
constexpr std::string_view kColorMeasure = "#40A9FF";
constexpr std::string_view kColorHeader = "#F28C28";
constexpr std::string_view kColorWarning = "#FF3B30";
constexpr std::string_view kColorBarline = "#C62828";
constexpr std::string_view kColorEnding = "#7B61FF";
constexpr std::string_view kColorNavigation = "#00E5FF";
constexpr std::string_view kColorMultiRest = "#FFD400";
constexpr std::string_view kColorPrinted = "#FFD400";
constexpr std::string_view kColorInk = "#FFFFFF";

// 页面 overlay 单边上限：大页等比缩小，框/标签按输出尺度重算，保证缩后仍可读。
constexpr int kMaxPageSide = 2600;
// contact sheet 的画布上限；超出时等比缩小缩略图，而不是无限加长。
constexpr int kMaxContactWidth = 2000;
constexpr int kMaxContactHeight = 3000;
constexpr int kContactColumns = 8;
constexpr int kContactCellWidth = 240;
constexpr int kContactGap = 8;
constexpr int kContactPad = 10;
constexpr int kLegendSwatch = 10;

enum class OverlayDraw {
    kRectSolid,
    kRectDashed,
    kVerticalLine,
    kBracket,
    kTagAt,
    kBanner,
    kContactCell,
};

enum class TagPlace {
    kAbove,
    kInsideTopLeft,
    kInsideBottomLeft,
    kAtAnchor,
};

struct LegendEntry {
    std::string color;
    std::string label;
};

struct DrawStyle {
    int thickness{2};
    double font_scale{0.5};
    int font_thickness{1};
    int pad{3};
};

struct AnnotationItem {
    std::string image;
    std::string space;   // page | contact
    std::string kind;
    common::Rect bbox;
    std::string color;
    std::string label;      // 机器可读记录里的完整文字（进 annotations）
    std::string tag_text;   // 图上只画这段短文字（空=用 label）；避免长 message 盖住乐谱
    std::string side;       // barline 专用："start"=本格左缘 / "end"=本格右缘；空=不适用
    bool draw_tag{true};
    std::optional<double> confidence;
    std::optional<std::string> reason;
    int page{0};      // 1 起；0=不适用
    int system{0};    // 1 起；0=不适用
    int measure{0};   // 显示格序号，1 起；0=不适用
    OverlayDraw draw{OverlayDraw::kRectSolid};
    TagPlace tag_place{TagPlace::kAbove};
    int file_rank{0};
    int seq{0};
};

struct FileRecord {
    std::string image;
    std::string space;
    std::optional<double> scale;
};

struct PagePlan {
    int page{0};
    int page_width{0};
    int page_height{0};
    double scale{1.0};
    int out_width{1};
    int out_height{1};
    DrawStyle style;
    std::vector<LegendEntry> legend;
    std::vector<AnnotationItem> items;
    std::string footer;
    bool has_banner{false};
    common::Rect banner_bbox;
    std::string banner_text;
};

struct PageCanvas {
    cv::Mat bgr;
    int origin_y{0};
};

struct LegendLayout {
    int height{0};
    int rows{1};
    std::vector<cv::Point> positions;
};

class AnnotationLog {
public:
    void add_file(FileRecord file) { files_.push_back(std::move(file)); }

    void add(AnnotationItem item) {
        item.seq = next_seq_++;
        items_.push_back(std::move(item));
    }

    common::Json to_json(bool images) const;

private:
    std::vector<FileRecord> files_;
    std::vector<AnnotationItem> items_;
    int next_seq_{0};
};

// ---------------------------------------------------------------- 文本与颜色

cv::Scalar bgr_of(std::string_view hex) {
    std::string_view digits = hex;
    if (!digits.empty() && digits.front() == '#') {
        digits.remove_prefix(1);
    }
    if (digits.size() != 6) {
        return cv::Scalar(255, 255, 255);
    }
    const auto channel = [&digits](std::size_t offset) {
        return static_cast<double>(std::stoi(std::string(digits.substr(offset, 2)), nullptr, 16));
    };
    return cv::Scalar(channel(4), channel(2), channel(0));
}

std::string format_fixed(double value, int precision) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.*f", precision, value);
    return buffer;
}

int text_pixel_height(double font_scale, int thickness) {
    int baseline = 0;
    const cv::Size size =
        cv::getTextSize("Ag", cv::FONT_HERSHEY_SIMPLEX, font_scale, thickness, &baseline);
    return size.height + baseline;
}

int text_pixel_width(const std::string& text, double font_scale, int thickness) {
    int baseline = 0;
    return cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, font_scale, thickness, &baseline).width;
}

DrawStyle style_for(int width, int height) {
    const int short_side = std::max(1, std::min(width, height));
    DrawStyle style;
    style.thickness = std::clamp(short_side / 900 + 2, 2, 4);
    style.font_scale = std::clamp(static_cast<double>(short_side) * 0.012 / 30.0, 0.45, 1.1);
    style.font_thickness = std::max(1, style.thickness - 2);
    style.pad = std::max(2, style.thickness);
    return style;
}

std::string ellipsize(const std::string& text, const DrawStyle& style, int max_width) {
    if (max_width <= 0 || text.empty()) {
        return {};
    }
    if (text_pixel_width(text, style.font_scale, style.font_thickness) <= max_width) {
        return text;
    }
    std::string shown = text;
    while (shown.size() > 2) {
        shown.pop_back();
        const std::string candidate = shown + "..";
        if (text_pixel_width(candidate, style.font_scale, style.font_thickness) <= max_width) {
            return candidate;
        }
    }
    return "..";
}

cv::Size tag_size(const std::string& text, const DrawStyle& style) {
    const int swatch = std::max(2, style.thickness);
    const int width =
        text_pixel_width(text, style.font_scale, style.font_thickness) + swatch + style.pad * 2 + 2;
    const int height =
        text_pixel_height(style.font_scale, style.font_thickness) + style.pad * 2 + 2;
    return cv::Size(std::max(8, width), std::max(8, height));
}

// 标签：黑底、白字、左侧色条（色条绑定 overlay 颜色，文字仍是主证据）。
void draw_tag(cv::Mat& canvas, int x, int y, const std::string& text, std::string_view accent,
              const DrawStyle& style, const cv::Rect& area) {
    if (text.empty() || area.empty()) {
        return;
    }
    const std::string shown = ellipsize(text, style, area.width - style.pad * 2 - 4);
    if (shown.empty()) {
        return;
    }
    const cv::Size size = tag_size(shown, style);
    const int max_left = std::max(area.x, area.x + area.width - size.width);
    const int max_top = std::max(area.y, area.y + area.height - size.height);
    const int left = std::clamp(x, area.x, max_left);
    const int top = std::clamp(y, area.y, max_top);
    const cv::Rect box(left, top, size.width, size.height);
    cv::rectangle(canvas, box, cv::Scalar(0, 0, 0), cv::FILLED);
    cv::rectangle(canvas, box, bgr_of(accent), 1, cv::LINE_AA);
    const int swatch = std::max(2, style.thickness);
    cv::rectangle(canvas, cv::Rect(left, top, swatch, size.height), bgr_of(accent), cv::FILLED);
    int baseline = 0;
    const cv::Size text_size = cv::getTextSize(shown, cv::FONT_HERSHEY_SIMPLEX, style.font_scale,
                                               style.font_thickness, &baseline);
    cv::putText(canvas, shown,
                cv::Point(left + swatch + style.pad,
                          top + style.pad + text_size.height - baseline),
                cv::FONT_HERSHEY_SIMPLEX, style.font_scale, bgr_of(kColorInk),
                style.font_thickness, cv::LINE_AA);
}

void draw_plain_text(cv::Mat& canvas, int left, int baseline_y, const std::string& text,
                     std::string_view color, const DrawStyle& style) {
    if (text.empty()) {
        return;
    }
    const std::string shown = ellipsize(text, style, std::max(0, canvas.cols - left - style.pad));
    if (shown.empty()) {
        return;
    }
    cv::putText(canvas, shown, cv::Point(left, baseline_y), cv::FONT_HERSHEY_SIMPLEX,
                style.font_scale, bgr_of(color), style.font_thickness, cv::LINE_AA);
}

// ---------------------------------------------------------------- 图例与图幅

std::vector<LegendEntry> systems_legend() {
    return {
        {std::string(kColorSystem), "system"},
        {std::string(kColorMeasure), "measure"},
        {std::string(kColorHeader), "header"},
        {std::string(kColorWarning), "warning"},
        {std::string(kColorMultiRest), "multirest"},
        {std::string(kColorBarline), "barline/repeat (start=left,end=right)"},
        {std::string(kColorEnding), "ending"},
        {std::string(kColorNavigation), "navigation"},
        {std::string(kColorPrinted), "printed"},
    };
}

std::vector<LegendEntry> measures_legend() {
    return {
        {std::string(kColorSystem), "system"},
        {std::string(kColorMeasure), "measure"},
        {std::string(kColorPrinted), "printed"},
        {std::string(kColorMultiRest), "multirest"},
        {std::string(kColorHeader), "header"},
        {std::string(kColorBarline), "barline (start=left,end=right)"},
        {std::string(kColorWarning), "warning"},
    };
}

LegendLayout layout_legend(int width, const std::vector<LegendEntry>& entries,
                           const DrawStyle& style) {
    LegendLayout layout;
    const double font_scale = style.font_scale * 0.85;
    const int text_thickness = 1;
    const int row_height = text_pixel_height(font_scale, text_thickness) + 10;
    const int left_pad = style.pad * 2;
    int cursor = left_pad;
    int row = 0;
    for (const LegendEntry& entry : entries) {
        const int entry_width = kLegendSwatch + 4 +
                                text_pixel_width(entry.label, font_scale, text_thickness) + 18;
        if (cursor + entry_width > width - style.pad && cursor > left_pad) {
            ++row;
            cursor = left_pad;
        }
        layout.positions.emplace_back(cursor, left_pad + row * row_height);
        cursor += entry_width;
    }
    layout.rows = row + 1;
    layout.height = layout.rows * row_height + style.pad * 2;
    return layout;
}

void draw_legend(cv::Mat& canvas, int width, const std::vector<LegendEntry>& entries,
                 const DrawStyle& style, const LegendLayout& layout) {
    cv::rectangle(canvas, cv::Rect(0, 0, width, layout.height), cv::Scalar(28, 28, 28),
                  cv::FILLED);
    const double font_scale = style.font_scale * 0.85;
    const int text_thickness = 1;
    const int text_height = text_pixel_height(font_scale, text_thickness);
    for (std::size_t index = 0; index < entries.size() && index < layout.positions.size();
         ++index) {
        const cv::Point origin = layout.positions[index];
        const int swatch_y = origin.y + (text_height + 10 - kLegendSwatch) / 2;
        cv::rectangle(canvas, cv::Rect(origin.x, swatch_y, kLegendSwatch, kLegendSwatch),
                      bgr_of(entries[index].color), cv::FILLED);
        cv::putText(canvas, entries[index].label,
                    cv::Point(origin.x + kLegendSwatch + 4, origin.y + text_height),
                    cv::FONT_HERSHEY_SIMPLEX, font_scale, cv::Scalar(255, 255, 255),
                    text_thickness, cv::LINE_AA);
    }
    cv::line(canvas, cv::Point(0, layout.height - 1), cv::Point(width - 1, layout.height - 1),
             cv::Scalar(90, 90, 90), 1);
}

void draw_footer(cv::Mat& canvas, int top, int width, int height, const std::string& text,
                 const DrawStyle& style) {
    if (height <= 0) {
        return;
    }
    cv::rectangle(canvas, cv::Rect(0, top, width, height), cv::Scalar(28, 28, 28), cv::FILLED);
    const double font_scale = style.font_scale * 0.8;
    const int text_height = text_pixel_height(font_scale, 1);
    draw_plain_text(canvas, style.pad * 2, top + (height + text_height) / 2, text, kColorInk,
                    DrawStyle{1, font_scale, 1, style.pad});
}

// ---------------------------------------------------------------- 基本绘制

cv::Rect to_cv(const common::Rect& rect) {
    return cv::Rect(rect.x, rect.y, rect.width, rect.height);
}

cv::Mat image_to_bgr(const common::Image& image) {
    if (image.empty()) {
        return cv::Mat();
    }
    if (image.channels == 3) {
        cv::Mat rgb(image.height, image.width, CV_8UC3,
                    const_cast<uint8_t*>(image.pixels.data()));
        cv::Mat bgr;
        cv::cvtColor(rgb, bgr, cv::COLOR_RGB2BGR);
        return bgr;
    }
    if (image.channels == 1) {
        cv::Mat gray(image.height, image.width, CV_8UC1,
                     const_cast<uint8_t*>(image.pixels.data()));
        cv::Mat bgr;
        cv::cvtColor(gray, bgr, cv::COLOR_GRAY2BGR);
        return bgr;
    }
    return cv::Mat();
}

common::Image bgr_to_image(const cv::Mat& bgr) {
    common::Image image;
    if (bgr.empty() || bgr.type() != CV_8UC3) {
        return image;
    }
    cv::Mat rgb;
    cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    image.width = rgb.cols;
    image.height = rgb.rows;
    image.channels = 3;
    image.pixels.assign(rgb.data, rgb.data + rgb.total() * rgb.elemSize());
    return image;
}

void log_failure(const std::string& message) {
    std::cerr << "skeleton review: " << message << "\n";
}

bool write_png(const cv::Mat& bgr, const fs::path& path) {
    if (bgr.empty()) {
        log_failure("empty canvas for " + path.string());
        return false;
    }
    const common::Image image = bgr_to_image(bgr);
    const common::Result<void> written = common::encode_png(image, path);
    if (!written) {
        log_failure("cannot write " + path.string() + ": " + written.error().message);
        return false;
    }
    return true;
}

void draw_dashed_line(cv::Mat& canvas, cv::Point from, cv::Point to, const cv::Scalar& color,
                      int thickness, int dash) {
    const int step = std::max(4, dash);
    if (from.y == to.y) {
        const int x0 = std::min(from.x, to.x);
        const int x1 = std::max(from.x, to.x);
        for (int x = x0; x < x1; x += step * 2) {
            cv::line(canvas, cv::Point(x, from.y), cv::Point(std::min(x + step, x1), from.y),
                     color, thickness, cv::LINE_AA);
        }
        return;
    }
    const int y0 = std::min(from.y, to.y);
    const int y1 = std::max(from.y, to.y);
    for (int y = y0; y < y1; y += step * 2) {
        cv::line(canvas, cv::Point(from.x, y), cv::Point(from.x, std::min(y + step, y1)),
                 color, thickness, cv::LINE_AA);
    }
}

void draw_dashed_rect(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color,
                      int thickness) {
    if (rect.width <= 0 || rect.height <= 0) {
        return;
    }
    const int dash = std::max(6, thickness * 4 + 4);
    draw_dashed_line(canvas, cv::Point(rect.x, rect.y), cv::Point(rect.x + rect.width, rect.y),
                     color, thickness, dash);
    draw_dashed_line(canvas,
                     cv::Point(rect.x, rect.y + rect.height),
                     cv::Point(rect.x + rect.width, rect.y + rect.height), color, thickness,
                     dash);
    draw_dashed_line(canvas, cv::Point(rect.x, rect.y), cv::Point(rect.x, rect.y + rect.height),
                     color, thickness, dash);
    draw_dashed_line(canvas,
                     cv::Point(rect.x + rect.width, rect.y),
                     cv::Point(rect.x + rect.width, rect.y + rect.height), color, thickness,
                     dash);
}

cv::Rect map_page_rect(const PagePlan& plan, int origin_y, const common::Rect& rect) {
    const double scale = plan.scale;
    const int x = static_cast<int>(std::lround(static_cast<double>(rect.x) * scale));
    const int y = static_cast<int>(std::lround(static_cast<double>(rect.y) * scale)) + origin_y;
    const int width =
        std::max(1, static_cast<int>(std::lround(static_cast<double>(rect.width) * scale)));
    const int height =
        std::max(1, static_cast<int>(std::lround(static_cast<double>(rect.height) * scale)));
    return cv::Rect(x, y, width, height);
}

// ---------------------------------------------------------------- 记录与 JSON

common::Json rect_to_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

common::Json AnnotationLog::to_json(bool images) const {
    common::Json root;
    root["schema_version"] = 1;
    root["layer"] = "skeleton";
    root["images_written"] = images;

    common::Json files = common::Json::array();
    for (const FileRecord& file : files_) {
        common::Json entry;
        entry["image"] = file.image;
        entry["space"] = file.space;
        entry["written"] = images;
        if (file.scale.has_value()) {
            entry["scale"] = *file.scale;
        } else {
            entry["scale"] = nullptr;
        }
        files.push_back(std::move(entry));
    }
    root["files"] = std::move(files);

    std::vector<const AnnotationItem*> sorted;
    sorted.reserve(items_.size());
    for (const AnnotationItem& item : items_) {
        sorted.push_back(&item);
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const AnnotationItem* a, const AnnotationItem* b) {
                         if (a->file_rank != b->file_rank) {
                             return a->file_rank < b->file_rank;
                         }
                         if (a->page != b->page) {
                             return a->page < b->page;
                         }
                         if (a->system != b->system) {
                             return a->system < b->system;
                         }
                         if (a->measure != b->measure) {
                             return a->measure < b->measure;
                         }
                         if (a->side != b->side) {
                             return a->side < b->side;
                         }
                         if (a->bbox.y != b->bbox.y) {
                             return a->bbox.y < b->bbox.y;
                         }
                         if (a->bbox.x != b->bbox.x) {
                             return a->bbox.x < b->bbox.x;
                         }
                         if (a->kind != b->kind) {
                             return a->kind < b->kind;
                         }
                         if (a->label != b->label) {
                             return a->label < b->label;
                         }
                         return a->seq < b->seq;
                     });

    common::Json items = common::Json::array();
    for (const AnnotationItem* item : sorted) {
        common::Json entry;
        entry["image"] = item->image;
        entry["space"] = item->space;
        entry["kind"] = item->kind;
        entry["bbox"] = rect_to_json(item->bbox);
        entry["color"] = item->color;
        entry["label"] = item->label;
        if (!item->side.empty()) {
            entry["side"] = item->side;
        }
        entry["confidence"] = item->confidence.has_value() ? common::Json(*item->confidence)
                                                           : common::Json(nullptr);
        entry["reason"] = item->reason.has_value() ? common::Json(*item->reason)
                                                   : common::Json(nullptr);
        if (item->page > 0) {
            entry["page"] = item->page;
        }
        if (item->system > 0) {
            entry["system"] = item->system;
        }
        if (item->measure > 0) {
            entry["measure"] = item->measure;
        }
        items.push_back(std::move(entry));
    }
    root["items"] = std::move(items);
    return root;
}

// ---------------------------------------------------------------- 几何小工具

AnnotationItem make_annotation(std::string_view kind, common::Rect bbox, std::string_view color,
                               std::string label, OverlayDraw draw, TagPlace tag_place) {
    AnnotationItem item;
    item.kind = std::string(kind);
    item.bbox = bbox;
    item.color = std::string(color);
    item.label = std::move(label);
    item.draw = draw;
    item.tag_place = tag_place;
    return item;
}

common::Rect clamp_rect(const common::Rect& rect, int page_width, int page_height) {
    return common::clamp(rect, page_width, page_height);
}

common::Rect anchor_rect(const common::Rect& box, int width, int height, bool right_align,
                         int page_width, int page_height) {
    const int w = std::clamp(width, 1, std::max(1, page_width));
    const int h = std::clamp(height, 1, std::max(1, page_height));
    int x = right_align ? box.x1() - w : box.x;
    x = std::clamp(x, 0, std::max(0, page_width - w));
    int y = box.y - h;
    y = std::clamp(y, 0, std::max(0, page_height - h));
    return common::Rect{x, y, w, h};
}

const SystemLayout* find_system(const SkeletonResult& result, int index) {
    for (const SystemLayout& system : result.meta.systems) {
        if (system.index == index) {
            return &system;
        }
    }
    return nullptr;
}

const MeasureCrop* find_measure(const SkeletonResult& result, int index) {
    for (const MeasureCrop& measure : result.measures) {
        if (measure.index == index) {
            return &measure;
        }
    }
    return nullptr;
}

std::string barline_side_name(BarlineSide side) {
    return side == BarlineSide::kStart ? "start" : "end";
}

std::string barline_label(BarlineKind kind) {
    switch (kind) {
        case BarlineKind::kSingle:
            return "barline";
        case BarlineKind::kDouble:
            return "barline double";
        case BarlineKind::kFinal:
            return "barline final";
        case BarlineKind::kRepeatStart:
            return "repeat start";
        case BarlineKind::kRepeatEnd:
            return "repeat end";
        case BarlineKind::kRepeatBoth:
            return "repeat both";
    }
    return "barline";
}

// 图上只画短符号（低频记号），完整 kind 留在 annotations。
std::string barline_short_tag(BarlineKind kind) {
    switch (kind) {
        case BarlineKind::kDouble:
            return "||";
        case BarlineKind::kFinal:
            return "|]";
        case BarlineKind::kRepeatStart:
            return "|:";
        case BarlineKind::kRepeatEnd:
            return ":|";
        case BarlineKind::kRepeatBoth:
            return ":|:";
        case BarlineKind::kSingle:
        default:
            return {};
    }
}

std::string navigation_label(NavigationKind kind) {
    switch (kind) {
        case NavigationKind::kSegno:
            return "segno";
        case NavigationKind::kCoda:
            return "coda";
        case NavigationKind::kFine:
            return "fine";
        case NavigationKind::kDc:
            return "D.C.";
        case NavigationKind::kDs:
            return "D.S.";
        case NavigationKind::kToCoda:
            return "to coda";
    }
    return "navigation";
}

std::string page_file_name(int page_index, bool measures_view) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "page_%03d.%s.png", page_index + 1,
                  measures_view ? "measures" : "systems");
    return buffer;
}

int page_file_rank(int page_index, bool measures_view) {
    return (page_index + 1) * 4 + (measures_view ? 1 : 0);
}

std::string page_footer(int page_index, int page_count, bool measures_view,
                        const PagePlan& plan, int system_count, int measure_count,
                        int warning_count) {
    return "layer=skeleton page=" + std::to_string(page_index + 1) + "/" +
           std::to_string(page_count) + " view=" + (measures_view ? "measures" : "systems") +
           " scale=" + format_fixed(plan.scale, 3) +
           " systems=" + std::to_string(system_count) +
           " measures=" + std::to_string(measure_count) +
           " warnings=" + std::to_string(warning_count);
}

// ---------------------------------------------------------------- 页面绘制引擎

void draw_item_tag(cv::Mat& canvas, const AnnotationItem& item, const cv::Rect& mapped,
                   const DrawStyle& style, const cv::Rect& area) {
    if (!item.draw_tag) {
        return;
    }
    const std::string& text = item.tag_text.empty() ? item.label : item.tag_text;
    if (text.empty()) {
        return;
    }
    const cv::Size size = tag_size(text, style);
    int x = mapped.x;
    int y = mapped.y;
    switch (item.tag_place) {
        case TagPlace::kAbove:
            y = mapped.y - size.height - 2;
            break;
        case TagPlace::kInsideTopLeft:
            x = mapped.x + 2;
            y = mapped.y + 2;
            break;
        case TagPlace::kInsideBottomLeft:
            x = mapped.x + 2;
            y = mapped.y + mapped.height - size.height - 2;
            break;
        case TagPlace::kAtAnchor:
            break;
    }
    draw_tag(canvas, x, y, text, item.color, style, area);
}

void draw_page_plan(cv::Mat& canvas, const PagePlan& plan, int origin_y) {
    const cv::Rect page_area(0, origin_y, plan.out_width, plan.out_height);
    const cv::Rect canvas_area(0, 0, canvas.cols, canvas.rows);
    const cv::Rect area = page_area & canvas_area;
    if (area.empty()) {
        return;
    }
    if (plan.has_banner) {
        const cv::Rect mapped = map_page_rect(plan, origin_y, plan.banner_bbox) & area;
        if (!mapped.empty()) {
            cv::rectangle(canvas, mapped, cv::Scalar(0, 0, 0), cv::FILLED);
            cv::rectangle(canvas, mapped, bgr_of(kColorWarning), 1);
            draw_plain_text(canvas, mapped.x + plan.style.pad,
                            mapped.y + mapped.height - plan.style.pad,
                            plan.banner_text, kColorWarning, plan.style);
        }
    }
    for (const AnnotationItem& item : plan.items) {
        if (item.draw == OverlayDraw::kBanner) {
            continue;   // 全局 warning 条由 plan.banner 统一画，避免重复覆盖
        }
        const cv::Rect mapped = map_page_rect(plan, origin_y, item.bbox);
        const cv::Rect clipped = mapped & area;
        const cv::Scalar color = bgr_of(item.color);
        switch (item.draw) {
            case OverlayDraw::kRectSolid:
                if (!clipped.empty()) {
                    cv::rectangle(canvas, clipped, color, plan.style.thickness, cv::LINE_AA);
                }
                draw_item_tag(canvas, item, mapped, plan.style, area);
                break;
            case OverlayDraw::kRectDashed:
                if (!clipped.empty()) {
                    draw_dashed_rect(canvas, clipped, color, std::max(2, plan.style.thickness - 1));
                }
                draw_item_tag(canvas, item, mapped, plan.style, area);
                break;
            case OverlayDraw::kVerticalLine:
                if (!clipped.empty()) {
                    cv::rectangle(canvas, clipped, color, cv::FILLED);
                }
                draw_item_tag(canvas, item, mapped, plan.style, area);
                break;
            case OverlayDraw::kBracket: {
                if (!clipped.empty()) {
                    const int thickness = std::max(2, plan.style.thickness);
                    cv::line(canvas, cv::Point(clipped.x, clipped.y),
                             cv::Point(clipped.x + clipped.width, clipped.y), color, thickness,
                             cv::LINE_AA);
                    const int tick = std::max(4, clipped.height);
                    cv::line(canvas, cv::Point(clipped.x, clipped.y),
                             cv::Point(clipped.x, clipped.y + tick), color, thickness,
                             cv::LINE_AA);
                    cv::line(canvas, cv::Point(clipped.x + clipped.width, clipped.y),
                             cv::Point(clipped.x + clipped.width, clipped.y + tick), color,
                             thickness, cv::LINE_AA);
                }
                draw_item_tag(canvas, item, mapped, plan.style, area);
                break;
            }
            case OverlayDraw::kTagAt:
                draw_item_tag(canvas, item, mapped, plan.style, area);
                break;
            case OverlayDraw::kBanner:
            case OverlayDraw::kContactCell:
                break;
        }
    }
}

PageCanvas compose_page_canvas(const common::Image& page, const PagePlan& plan) {
    PageCanvas result;
    cv::Mat base = image_to_bgr(page);
    if (base.empty()) {
        return result;
    }
    cv::Mat scaled;
    if (plan.scale < 1.0) {
        cv::resize(base, scaled, cv::Size(plan.out_width, plan.out_height), 0.0, 0.0,
                   cv::INTER_AREA);
    } else {
        scaled = base;
    }
    const LegendLayout legend = layout_legend(plan.out_width, plan.legend, plan.style);
    const int footer_height =
        plan.footer.empty() ? 0
                            : text_pixel_height(plan.style.font_scale * 0.8, 1) +
                                  plan.style.pad * 2;
    const int total_height = legend.height + plan.out_height + footer_height;
    cv::Mat canvas(total_height, plan.out_width, CV_8UC3, cv::Scalar(255, 255, 255));
    draw_legend(canvas, plan.out_width, plan.legend, plan.style, legend);
    scaled.copyTo(canvas(cv::Rect(0, legend.height, plan.out_width, plan.out_height)));
    if (footer_height > 0) {
        draw_footer(canvas, legend.height + plan.out_height, plan.out_width, footer_height,
                    plan.footer, plan.style);
    }
    draw_page_plan(canvas, plan, legend.height);
    result.bgr = std::move(canvas);
    result.origin_y = legend.height;
    return result;
}

// ---------------------------------------------------------------- 页面 overlay 计划

PagePlan plan_page(int page_index, int page_width, int page_height, int page_count,
                   const SkeletonResult& result, const std::vector<int>& warning_pages,
                   int global_attach_page, bool measures_view) {
    PagePlan plan;
    plan.page = page_index;
    plan.page_width = page_width;
    plan.page_height = page_height;
    const int long_side = std::max(page_width, page_height);
    plan.scale =
        long_side > kMaxPageSide ? static_cast<double>(kMaxPageSide) / long_side : 1.0;
    plan.out_width = std::max(1, static_cast<int>(std::lround(page_width * plan.scale)));
    plan.out_height = std::max(1, static_cast<int>(std::lround(page_height * plan.scale)));
    plan.style = style_for(plan.out_width, plan.out_height);
    plan.legend = measures_view ? measures_legend() : systems_legend();

    const std::string image = page_file_name(page_index, measures_view);
    const int rank = page_file_rank(page_index, measures_view);
    int system_count = 0;
    int measure_count = 0;
    int warning_count = 0;
    std::map<int, int> multirest_drawn;   // measure index -> count（避免 meta 与 crop 重复画）

    const auto add = [&plan, &image, &rank, page_index](AnnotationItem item) {
        item.image = image;
        item.space = "page";
        item.file_rank = rank;
        if (item.page == 0) {
            item.page = page_index + 1;
        }
        plan.items.push_back(std::move(item));
    };

    // 系统带（绿）。
    for (const SystemLayout& system : result.meta.systems) {
        if (system.page != page_index) {
            continue;
        }
        const common::Rect band = clamp_rect(system.band, page_width, page_height);
        if (band.empty()) {
            continue;
        }
        ++system_count;
        std::string label = "S" + std::to_string(system.index);
        if (measures_view) {
            int first_measure = 0;
            int last_measure = 0;
            for (const MeasureCrop& measure : result.measures) {
                if (measure.page != page_index || measure.system != system.index) {
                    continue;
                }
                if (first_measure == 0) {
                    first_measure = measure.index;
                }
                last_measure = measure.index;
            }
            if (first_measure > 0) {
                label += " M" + std::to_string(first_measure) + "-" +
                         std::to_string(last_measure);
            }
        }
        AnnotationItem item = make_annotation("system", band, kColorSystem, std::move(label),
                                              OverlayDraw::kRectSolid, TagPlace::kInsideTopLeft);
        item.system = system.index;
        add(std::move(item));
    }

    // 小节框（蓝）+ 印刷号（黄）+ 多小节休止（黄虚线）+ header 排除区（橙）。
    for (const MeasureCrop& measure : result.measures) {
        if (measure.page != page_index) {
            continue;
        }
        const common::Rect box = clamp_rect(measure.box, page_width, page_height);
        if (box.empty()) {
            continue;
        }
        ++measure_count;
        AnnotationItem item = make_annotation("measure", box, kColorMeasure,
                                              "M" + std::to_string(measure.index),
                                              OverlayDraw::kRectSolid, TagPlace::kInsideTopLeft);
        item.system = measure.system;
        item.measure = measure.index;
        add(std::move(item));

        if (measure.printed > 0) {
            const common::Rect anchor =
                anchor_rect(box, std::min(box.width, 80), std::max(12, box.height / 6), true,
                            page_width, page_height);
            AnnotationItem printed =
                make_annotation("printed_number", anchor, kColorPrinted,
                                "#" + std::to_string(measure.printed), OverlayDraw::kTagAt,
                                TagPlace::kAtAnchor);
            printed.system = measure.system;
            printed.measure = measure.index;
            add(std::move(printed));
        }
        if (measure.multi_rest_count > 1) {
            AnnotationItem rest =
                make_annotation("multirest", box, kColorMultiRest,
                                "x" + std::to_string(measure.multi_rest_count),
                                OverlayDraw::kRectDashed, TagPlace::kInsideBottomLeft);
            rest.system = measure.system;
            rest.measure = measure.index;
            add(std::move(rest));
            multirest_drawn.emplace(measure.index, measure.multi_rest_count);
        }
        if (measure.header_clipped) {
            const SystemLayout* system = find_system(result, measure.system);
            const int left = system != nullptr ? system->band.x : box.x;
            const int right = box.x;
            int top = box.y;
            int bottom = box.y1();
            if (system != nullptr && !system->staff_lines.empty() &&
                !system->tab_lines.empty()) {
                const double deg = system->deg > 0.0f ? static_cast<double>(system->deg) : 1.0;
                top = static_cast<int>(std::lround(static_cast<double>(system->staff_lines.front()) -
                                                   deg * 0.5));
                bottom = static_cast<int>(
                    std::lround(static_cast<double>(system->tab_lines.back()) + deg * 0.5));
            }
            if (right - left > 2) {
                const common::Rect header =
                    clamp_rect(common::Rect{left, top, right - left, bottom - top}, page_width,
                               page_height);
                if (!header.empty()) {
                    AnnotationItem item_header =
                        make_annotation("excluded_header", header, kColorHeader, "header",
                                        OverlayDraw::kRectSolid, TagPlace::kInsideTopLeft);
                    item_header.system = measure.system;
                    item_header.measure = measure.index;
                    add(std::move(item_header));
                }
            }
        }
    }

    // 小节线（红粗线）：side=end 画在所属显示格的小节框右边界，side=start 画左边界。
    // 反复段起始 |: 属于该格左缘（M3 的 |:、hanabi M67 / yuai M66 的 |: 都靠 side 定位）。
    for (const BarlineMark& mark : result.meta.barlines) {
        const MeasureCrop* measure = find_measure(result, mark.measure);
        if (measure == nullptr || measure->page != page_index) {
            continue;
        }
        const common::Rect box = clamp_rect(measure->box, page_width, page_height);
        if (box.empty()) {
            continue;
        }
        int top = box.y;
        int bottom = box.y1();
        const SystemLayout* system = find_system(result, measure->system);
        if (system != nullptr && !system->staff_lines.empty() && !system->tab_lines.empty()) {
            top = static_cast<int>(std::lround(static_cast<double>(system->staff_lines.front())));
            bottom = static_cast<int>(std::lround(static_cast<double>(system->tab_lines.back())));
        }
        const int thickness = std::max(2, plan.style.thickness);
        const bool at_start = mark.side == BarlineSide::kStart;
        const int line_x = at_start ? box.x - thickness / 2 : box.x1() - thickness / 2;
        const common::Rect line =
            clamp_rect(common::Rect{line_x, top, thickness, bottom - top}, page_width,
                       page_height);
        if (line.empty()) {
            continue;
        }
        AnnotationItem item =
            make_annotation("barline", line, kColorBarline, barline_label(mark.kind),
                            OverlayDraw::kVerticalLine, TagPlace::kAbove);
        // 单选小节线占绝大多数：只画线不画文字，避免每个小节边界都盖一条标签。
        item.draw_tag = mark.kind != BarlineKind::kSingle;
        item.tag_text = barline_short_tag(mark.kind);
        item.side = barline_side_name(mark.side);
        item.system = measure->system;
        item.measure = mark.measure;
        add(std::move(item));
    }

    // 反复次数 xN（红标签）。
    for (const RepeatMark& mark : result.meta.repeat_counts) {
        const MeasureCrop* measure = find_measure(result, mark.measure);
        if (measure == nullptr || measure->page != page_index) {
            continue;
        }
        const common::Rect box = clamp_rect(measure->box, page_width, page_height);
        if (box.empty()) {
            continue;
        }
        const common::Rect anchor =
            anchor_rect(box, std::min(box.width, 80), std::max(12, box.height / 6), true,
                        page_width, page_height);
        const std::string label = mark.times > 0 ? "x" + std::to_string(mark.times) : "x?";
        AnnotationItem item =
            make_annotation("repeat", anchor, kColorBarline, label, OverlayDraw::kTagAt,
                            TagPlace::kAtAnchor);
        item.system = measure->system;
        item.measure = mark.measure;
        add(std::move(item));
    }

    // ending/volta（紫括线）：跨显示格 from..to 的联合框上方。
    for (const EndingMark& mark : result.meta.endings) {
        common::Rect union_box;
        int top = std::numeric_limits<int>::max();
        for (const MeasureCrop& measure : result.measures) {
            if (measure.page != page_index || measure.index < mark.from_measure ||
                measure.index > mark.to_measure) {
                continue;
            }
            const common::Rect box = clamp_rect(measure.box, page_width, page_height);
            if (box.empty()) {
                continue;
            }
            union_box = union_box.empty() ? box : common::unite(union_box, box);
            const SystemLayout* system = find_system(result, measure.system);
            if (system != nullptr && !system->staff_lines.empty()) {
                top = std::min(top, static_cast<int>(
                                        std::lround(static_cast<double>(
                                            system->staff_lines.front()))));
            }
        }
        if (union_box.empty()) {
            continue;
        }
        if (top == std::numeric_limits<int>::max()) {
            top = union_box.y;
        }
        const int bar_top = std::max(0, top - std::max(4, plan.style.thickness * 2));
        const common::Rect bracket =
            clamp_rect(common::Rect{union_box.x, bar_top, union_box.width,
                                    std::max(6, plan.style.thickness * 3)},
                       page_width, page_height);
        if (bracket.empty()) {
            continue;
        }
        std::string label = "ending";
        if (mark.pass > 0) {
            label += " " + std::to_string(mark.pass);
        }
        AnnotationItem item = make_annotation("ending", bracket, kColorEnding, label,
                                              OverlayDraw::kBracket, TagPlace::kAbove);
        // 图上用 volta 惯用的短标号（1./2.），完整 pass 留在 annotations。
        item.tag_text = mark.pass > 0 ? std::to_string(mark.pass) + "." : "ending";
        item.measure = mark.from_measure;
        add(std::move(item));
    }

    // navigation（青标签）。
    for (const NavigationMark& mark : result.meta.navigations) {
        const MeasureCrop* measure = find_measure(result, mark.measure);
        if (measure == nullptr || measure->page != page_index) {
            continue;
        }
        const common::Rect box = clamp_rect(measure->box, page_width, page_height);
        if (box.empty()) {
            continue;
        }
        const common::Rect anchor =
            anchor_rect(box, std::min(box.width, 100), std::max(12, box.height / 6), false,
                        page_width, page_height);
        AnnotationItem item =
            make_annotation("navigation", anchor, kColorNavigation, navigation_label(mark.kind),
                            OverlayDraw::kTagAt, TagPlace::kAtAnchor);
        item.system = measure->system;
        item.measure = mark.measure;
        add(std::move(item));
    }

    // meta.multi_rests（黄虚线）；与 MeasureCrop.multi_rest_count 去重。
    for (const MultiRestMark& mark : result.meta.multi_rests) {
        const MeasureCrop* measure = find_measure(result, mark.first_measure);
        if (measure == nullptr || measure->page != page_index) {
            continue;
        }
        if (multirest_drawn.count(mark.first_measure) > 0) {
            continue;
        }
        const common::Rect box = clamp_rect(measure->box, page_width, page_height);
        if (box.empty()) {
            continue;
        }
        AnnotationItem item =
            make_annotation("multirest", box, kColorMultiRest, "x" + std::to_string(mark.count),
                            OverlayDraw::kRectDashed, TagPlace::kInsideBottomLeft);
        item.system = measure->system;
        item.measure = mark.first_measure;
        add(std::move(item));
        multirest_drawn.emplace(mark.first_measure, mark.count);
    }

    // warning（红虚线框）：有 page 归属的逐条画。
    for (std::size_t index = 0; index < result.warnings.size(); ++index) {
        const SkeletonWarning& warning = result.warnings[index];
        if (warning_pages[index] != page_index || !warning.where.has_value()) {
            continue;
        }
        const common::Rect box = clamp_rect(*warning.where, page_width, page_height);
        if (box.empty()) {
            continue;
        }
        ++warning_count;
        AnnotationItem item = make_annotation("warning", box, kColorWarning,
                                              warning.code + ": " + warning.message,
                                              OverlayDraw::kRectDashed, TagPlace::kAbove);
        // 图上只画原因码；完整 message 留在 annotations，避免长标签盖住乐谱。
        item.tag_text = warning.code;
        item.reason = warning.code;
        add(std::move(item));
    }

    // 无 page 归属的全局 warning：在首页顶部画红字条，annotations 逐条记录（page unknown）。
    if (!measures_view && page_index == global_attach_page) {
        std::map<std::string, int> code_counts;
        std::map<std::string, std::string> code_messages;
        for (std::size_t index = 0; index < result.warnings.size(); ++index) {
            if (warning_pages[index] >= 0) {
                continue;
            }
            const SkeletonWarning& warning = result.warnings[index];
            ++code_counts[warning.code];
            code_messages.emplace(warning.code, warning.message);
        }
        if (!code_counts.empty()) {
            std::string text = "global warnings:";
            for (const auto& [code, count] : code_counts) {
                text += " " + code + " x" + std::to_string(count);
            }
            const int banner_page_height = std::max(
                1, static_cast<int>(std::ceil(
                       static_cast<double>(text_pixel_height(plan.style.font_scale,
                                                             plan.style.font_thickness) +
                                           plan.style.pad * 2 + 4) /
                       plan.scale)));
            // 画在页面底部：系统上方常有印刷号/导航标签，放顶部会互相遮挡。
            const common::Rect banner =
                clamp_rect(common::Rect{0, page_height - banner_page_height, page_width,
                                        banner_page_height},
                           page_width, page_height);
            if (!banner.empty()) {
                plan.has_banner = true;
                plan.banner_bbox = banner;
                plan.banner_text = text;
                for (const auto& [code, count] : code_counts) {
                    AnnotationItem item = make_annotation(
                        "warning", banner, kColorWarning,
                        code + " x" + std::to_string(count) + ": " + code_messages.at(code),
                        OverlayDraw::kBanner, TagPlace::kAtAnchor);
                    item.reason = code;
                    add(std::move(item));
                }
            }
        }
    }

    plan.footer = page_footer(page_index, page_count, measures_view, plan, system_count,
                              measure_count, static_cast<int>(result.warnings.size()));
    return plan;
}

// ---------------------------------------------------------------- contact sheet

void render_systems_contact(const purify::PurifiedSet& set, const SkeletonResult& result,
                            const fs::path& dir, AnnotationLog& log) {
    std::vector<const SystemLayout*> systems;
    for (const SystemLayout& system : result.meta.systems) {
        if (system.band.width <= 0 || system.band.height <= 0) {
            continue;
        }
        if (system.page < 0 || static_cast<std::size_t>(system.page) >= set.pages.size() ||
            set.pages[static_cast<std::size_t>(system.page)].image.empty()) {
            continue;
        }
        systems.push_back(&system);
    }
    if (systems.empty()) {
        return;
    }
    const DrawStyle style = style_for(kMaxContactWidth, 1000);
    const int caption_height =
        text_pixel_height(style.font_scale * 0.9, 1) + 6;
    int target_width = 0;
    for (const SystemLayout* system : systems) {
        target_width = std::max(target_width, system->band.width);
    }
    target_width = std::clamp(target_width, 240, kMaxContactWidth);
    const auto total_height = [&systems, caption_height, style](int width) {
        long long total = kContactPad * 2;
        for (const SystemLayout* system : systems) {
            const int thumb_height = std::max(
                1, static_cast<int>(std::lround(static_cast<double>(system->band.height) *
                                                width / system->band.width)));
            total += thumb_height + caption_height + kContactGap;
        }
        (void)style;
        return total;
    };
    int width = target_width;
    for (int attempt = 0; attempt < 8 && total_height(width) > kMaxContactHeight; ++attempt) {
        width = std::max(240, static_cast<int>(width * 0.75));
        if (width == 240) {
            break;
        }
    }
    const int canvas_width = width + kContactPad * 2;
    const int canvas_height = static_cast<int>(total_height(width));
    cv::Mat canvas(canvas_height, canvas_width, CV_8UC3, cv::Scalar(255, 255, 255));
    int cursor = kContactPad;
    int cached_page = -1;
    cv::Mat cached_bgr;
    for (const SystemLayout* system : systems) {
        if (cached_page != system->page) {
            cached_bgr = image_to_bgr(
                set.pages[static_cast<std::size_t>(system->page)].image);
            cached_page = system->page;
        }
        if (cached_bgr.empty()) {
            continue;
        }
        const common::Rect band = clamp_rect(system->band, cached_bgr.cols, cached_bgr.rows);
        if (band.empty()) {
            continue;
        }
        const int thumb_height = std::max(
            1, static_cast<int>(std::lround(static_cast<double>(system->band.height) * width /
                                            system->band.width)));
        cv::Mat thumbnail;
        cv::resize(cached_bgr(to_cv(band)), thumbnail, cv::Size(width, thumb_height), 0.0, 0.0,
                   cv::INTER_AREA);
        std::string caption = "S" + std::to_string(system->index) + " p" +
                              format_fixed(static_cast<double>(system->page + 1), 0) +
                              " " + std::to_string(system->band.width) + "x" +
                              std::to_string(system->band.height) +
                              " deg=" + format_fixed(static_cast<double>(system->deg), 1);
        draw_plain_text(canvas, kContactPad, cursor + text_pixel_height(style.font_scale, 1),
                        caption, "#000000", style);
        cursor += caption_height;
        thumbnail.copyTo(canvas(cv::Rect(kContactPad, cursor, width, thumb_height)));
        cv::rectangle(canvas, cv::Rect(kContactPad, cursor, width, thumb_height),
                      bgr_of(kColorSystem), style.thickness, cv::LINE_AA);
        AnnotationItem item = make_annotation(
            "system", common::Rect{kContactPad, cursor, width, thumb_height}, kColorSystem,
            caption, OverlayDraw::kContactCell, TagPlace::kAtAnchor);
        item.image = "systems_contact.png";
        item.space = "contact";
        item.file_rank = 100000;
        item.page = system->page + 1;
        item.system = system->index;
        log.add(std::move(item));
        cursor += thumb_height + kContactGap;
    }
    if (write_png(canvas, dir / "systems_contact.png")) {
        log.add_file(FileRecord{"systems_contact.png", "contact", std::nullopt});
    }
}

void render_measures_contact(const SkeletonResult& result, const fs::path& dir,
                             AnnotationLog& log) {
    std::vector<const MeasureCrop*> measures;
    measures.reserve(result.measures.size());
    for (const MeasureCrop& measure : result.measures) {
        measures.push_back(&measure);
    }
    std::stable_sort(measures.begin(), measures.end(),
                     [](const MeasureCrop* a, const MeasureCrop* b) {
                         return a->index < b->index;
                     });
    if (measures.empty()) {
        return;
    }
    const DrawStyle style = style_for(kMaxContactWidth, 1000);
    const int caption_height = text_pixel_height(style.font_scale * 0.9, 1) + 6;
    double ratio = 0.45;
    for (const MeasureCrop* measure : measures) {
        if (measure->image.empty() || measure->image.width <= 0) {
            continue;
        }
        ratio = std::max(ratio, static_cast<double>(measure->image.height) /
                                    static_cast<double>(measure->image.width));
    }
    ratio = std::clamp(ratio, 0.20, 1.00);
    const int columns =
        std::min(kContactColumns, static_cast<int>(measures.size()));
    int cell_width = kContactCellWidth;
    int image_height = 0;
    int cell_height = 0;
    int rows = 0;
    int canvas_width = 0;
    int canvas_height = 0;
    for (int attempt = 0; attempt < 8; ++attempt) {
        cell_width = std::clamp(cell_width, 80, kContactCellWidth);
        image_height = std::max(40, static_cast<int>(std::lround(cell_width * ratio)));
        cell_height = image_height + caption_height + 4;
        rows = (static_cast<int>(measures.size()) + columns - 1) / columns;
        canvas_width = kContactPad * 2 + columns * cell_width + (columns - 1) * kContactGap;
        canvas_height = kContactPad * 2 + rows * cell_height + (rows - 1) * kContactGap;
        if (canvas_height <= kMaxContactHeight && canvas_width <= kMaxContactWidth + 64) {
            break;
        }
        cell_width = static_cast<int>(cell_width * 0.8);
        if (cell_width <= 80) {
            break;
        }
    }
    cv::Mat canvas(canvas_height, canvas_width, CV_8UC3, cv::Scalar(255, 255, 255));
    for (std::size_t index = 0; index < measures.size(); ++index) {
        const MeasureCrop& measure = *measures[index];
        const int column = static_cast<int>(index) % columns;
        const int row = static_cast<int>(index) / columns;
        const int cell_x = kContactPad + column * (cell_width + kContactGap);
        const int cell_y = kContactPad + row * (cell_height + kContactGap);
        std::string border_color = std::string(kColorMeasure);
        if (measure.multi_rest_count > 1) {
            border_color = std::string(kColorMultiRest);
        } else if (measure.header_clipped) {
            border_color = std::string(kColorHeader);
        }
        const cv::Rect cell(cell_x, cell_y, cell_width, cell_height);
        cv::rectangle(canvas, cell, bgr_of(border_color), style.thickness, cv::LINE_AA);
        if (!measure.image.empty()) {
            const cv::Mat source = image_to_bgr(measure.image);
            if (!source.empty()) {
                const double fit_scale =
                    std::min(static_cast<double>(cell_width - 4) / source.cols,
                             static_cast<double>(image_height - 4) / source.rows);
                const int target_w =
                    std::max(1, static_cast<int>(std::lround(source.cols * fit_scale)));
                const int target_h =
                    std::max(1, static_cast<int>(std::lround(source.rows * fit_scale)));
                cv::Mat thumbnail;
                cv::resize(source, thumbnail, cv::Size(target_w, target_h), 0.0, 0.0,
                           cv::INTER_AREA);
                const int offset_x = cell_x + (cell_width - target_w) / 2;
                const int offset_y = cell_y + (image_height - target_h) / 2;
                if (offset_x >= 0 && offset_y >= 0 && offset_x + target_w <= canvas.cols &&
                    offset_y + target_h <= canvas.rows) {
                    thumbnail.copyTo(canvas(cv::Rect(offset_x, offset_y, target_w, target_h)));
                }
            }
        }
        std::string caption = "M" + std::to_string(measure.index) + "/";
        caption += measure.printed > 0 ? "#" + std::to_string(measure.printed) : "-";
        if (measure.multi_rest_count > 1) {
            caption += " x" + std::to_string(measure.multi_rest_count);
        }
        if (measure.header_clipped) {
            caption += " hdr";
        }
        const int caption_width =
            text_pixel_width(caption, style.font_scale * 0.9, 1);
        const int caption_x = std::max(cell_x + 2, cell_x + (cell_width - caption_width) / 2);
        draw_plain_text(canvas, caption_x, cell_y + image_height + caption_height - 4, caption,
                        "#000000", DrawStyle{1, style.font_scale * 0.9, 1, style.pad});
        AnnotationItem item = make_annotation("measure", common::Rect{cell_x, cell_y, cell_width,
                                                                     cell_height},
                                              border_color, caption, OverlayDraw::kContactCell,
                                              TagPlace::kAtAnchor);
        item.image = "measures_contact.png";
        item.space = "contact";
        item.file_rank = 100001;
        item.page = measure.page + 1;
        item.system = measure.system;
        item.measure = measure.index;
        if (measure.multi_rest_count > 1) {
            item.reason = std::string("multi_rest");
        }
        log.add(std::move(item));
    }
    if (write_png(canvas, dir / "measures_contact.png")) {
        log.add_file(FileRecord{"measures_contact.png", "contact", std::nullopt});
    }
}

// ---------------------------------------------------------------- 主入口辅助

std::vector<int> classify_warnings(const purify::PurifiedSet& set,
                                   const SkeletonResult& result) {
    std::vector<int> page_of(result.warnings.size(), -1);
    for (std::size_t index = 0; index < result.warnings.size(); ++index) {
        const SkeletonWarning& warning = result.warnings[index];
        if (!warning.where.has_value()) {
            continue;
        }
        const common::Rect& rect = *warning.where;
        const int center_x = rect.x + rect.width / 2;
        const int center_y = rect.y + rect.height / 2;
        for (std::size_t page = 0; page < set.pages.size(); ++page) {
            const common::Image& image = set.pages[page].image;
            if (image.empty()) {
                continue;
            }
            if (center_x >= 0 && center_x < image.width && center_y >= 0 &&
                center_y < image.height) {
                page_of[index] = static_cast<int>(page);
                break;
            }
        }
    }
    return page_of;
}

bool page_has_measures(const SkeletonResult& result, int page_index) {
    for (const MeasureCrop& measure : result.measures) {
        if (measure.page == page_index) {
            return true;
        }
    }
    return false;
}

bool render_page_plan(const common::Image& page, const PagePlan& plan, bool measures_view,
                      const fs::path& dir, AnnotationLog& log) {
    const PageCanvas canvas = compose_page_canvas(page, plan);
    if (canvas.bgr.empty()) {
        log_failure("empty page canvas for " + page_file_name(plan.page, measures_view));
        return false;
    }
    const std::string file = page_file_name(plan.page, measures_view);
    if (!write_png(canvas.bgr, dir / file)) {
        return false;
    }
    log.add_file(FileRecord{file, "page", plan.scale});
    for (const AnnotationItem& item : plan.items) {
        log.add(item);
    }
    return true;
}

void append_page_plan(const PagePlan& plan, AnnotationLog& log) {
    for (const AnnotationItem& item : plan.items) {
        log.add(item);
    }
}

}  // namespace

void render_review(const purify::PurifiedSet& set, const SkeletonResult& result,
                   const ReviewOptions& options) {
    if (options.dir.empty() || (!options.images && !options.json)) {
        return;
    }
    std::error_code error;
    std::filesystem::create_directories(options.dir, error);
    if (error) {
        log_failure("cannot create review dir: " + options.dir.string());
        return;
    }

    AnnotationLog log;
    const std::vector<int> warning_pages = classify_warnings(set, result);
    const int page_count = static_cast<int>(set.pages.size());
    std::vector<int> drawable_pages;
    drawable_pages.reserve(set.pages.size());
    for (std::size_t page = 0; page < set.pages.size(); ++page) {
        if (!set.pages[page].image.empty()) {
            drawable_pages.push_back(static_cast<int>(page));
        }
    }
    const int global_attach_page = drawable_pages.empty() ? -1 : drawable_pages.front();

    if (options.images) {
        for (const int page : drawable_pages) {
            const common::Image& image = set.pages[static_cast<std::size_t>(page)].image;
            const PagePlan plan = plan_page(page, image.width, image.height, page_count, result,
                                            warning_pages, global_attach_page, false);
            (void)render_page_plan(image, plan, false, options.dir, log);
        }
        for (const int page : drawable_pages) {
            if (!page_has_measures(result, page)) {
                continue;
            }
            const common::Image& image = set.pages[static_cast<std::size_t>(page)].image;
            const PagePlan plan = plan_page(page, image.width, image.height, page_count, result,
                                            warning_pages, global_attach_page, true);
            (void)render_page_plan(image, plan, true, options.dir, log);
        }
        render_systems_contact(set, result, options.dir, log);
        render_measures_contact(result, options.dir, log);
    } else if (options.json) {
        // 只出 JSON 时仍然记录页面 overlay 的几何，不写 PNG（files 里 written=false）。
        for (const int page : drawable_pages) {
            const common::Image& image = set.pages[static_cast<std::size_t>(page)].image;
            const PagePlan systems =
                plan_page(page, image.width, image.height, page_count, result, warning_pages,
                          global_attach_page, false);
            append_page_plan(systems, log);
            if (page_has_measures(result, page)) {
                const PagePlan measures =
                    plan_page(page, image.width, image.height, page_count, result, warning_pages,
                              global_attach_page, true);
                append_page_plan(measures, log);
            }
        }
    }

    if (options.json) {
        const fs::path path = options.dir / "annotations.skeleton.json";
        std::ofstream stream(path, std::ios::binary);
        if (!stream) {
            log_failure("cannot write " + path.string());
            return;
        }
        stream << common::write_json_string(log.to_json(options.images)) << "\n";
    }
}

}  // namespace aiaomr::skeleton::detail
