#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "../internal.hpp"

// 中间导出：measure.json + measure_XXX.overlay.png。
// overlay 在底图上画：① 列中心线（每条 TabColumn 一条，浅蓝 #40A9FF，画在 TAB 弦带内）；
// ② 数字块外接框 + 证据 label（tab_digit 橙 #F28C28 / tab_tie 青 #00ACC1 / 原因码黄）。
// 颜色/线宽按 docs/spec/manual_review_spec.md §1.5/§2；所有绘制只用整数坐标与固定颜色，
// 输出可复现（两跑逐字节一致）。

namespace aiaomr::measure {
namespace {

namespace fs = std::filesystem;

struct Rgb {
    uint8_t r{0};
    uint8_t g{0};
    uint8_t b{0};
};

Rgb rgb_of(const std::string& hex) {
    // 只支持 #RRGGBB（本文件内的固定颜色表）；异常时回落低置信黄。
    if (hex.size() != 7 || hex.front() != '#') {
        return Rgb{0xFF, 0xD4, 0x00};
    }
    const auto nibble = [](char value) -> int {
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
    };
    Rgb color;
    color.r = static_cast<uint8_t>((nibble(hex[1]) << 4) | nibble(hex[2]));
    color.g = static_cast<uint8_t>((nibble(hex[3]) << 4) | nibble(hex[4]));
    color.b = static_cast<uint8_t>((nibble(hex[5]) << 4) | nibble(hex[6]));
    return color;
}

void set_pixel(common::Image& image, int x, int y, const Rgb& color) {
    if (x < 0 || x >= image.width || y < 0 || y >= image.height) {
        return;
    }
    uint8_t* pixel = image.pixel(x, y);
    if (image.channels == 1) {
        pixel[0] = static_cast<uint8_t>(
            (static_cast<int>(color.r) + color.g + color.b) / 3);
        return;
    }
    pixel[0] = color.r;
    pixel[1] = color.g;
    pixel[2] = color.b;
}

// 外接框 2 px（manual_review_spec §1.5：TAB 数字块外接框 2 px）。
void draw_rect(common::Image& image, const common::Rect& box, const Rgb& color) {
    constexpr int kThickness = 2;
    for (int thickness = 0; thickness < kThickness; ++thickness) {
        const int left = box.x - thickness;
        const int top = box.y - thickness;
        const int right = box.x1() + thickness - 1;
        const int bottom = box.y1() + thickness - 1;
        for (int x = left; x <= right; ++x) {
            set_pixel(image, x, top, color);
            set_pixel(image, x, bottom, color);
        }
        for (int y = top; y <= bottom; ++y) {
            set_pixel(image, left, y, color);
            set_pixel(image, right, y, color);
        }
    }
}

// 真实矢量字体：统一用 OpenCV Hershey（避免点阵字体缺字变问号）。
cv::Mat image_to_bgr(const common::Image& image) {
    if (image.empty()) {
        return {};
    }
    cv::Mat canvas(image.height, image.width, CV_8UC3);
    for (int y = 0; y < image.height; ++y) {
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* source = image.pixel(x, y);
            uint8_t* target = canvas.ptr<uint8_t>(y) + static_cast<std::size_t>(x) * 3;
            if (image.channels == 1) {
                target[0] = source[0];
                target[1] = source[0];
                target[2] = source[0];
            } else {
                target[0] = source[0];
                target[1] = source[1];
                target[2] = source[2];
            }
        }
    }
    return canvas;
}

common::Image bgr_to_image(const cv::Mat& canvas) {
    common::Image image;
    image.width = canvas.cols;
    image.height = canvas.rows;
    image.channels = 3;
    image.pixels.resize(static_cast<std::size_t>(canvas.total()) * 3);
    for (int y = 0; y < canvas.rows; ++y) {
        const uint8_t* source = canvas.ptr<uint8_t>(y);
        uint8_t* target = image.row(y);
        std::copy(source, source + static_cast<std::size_t>(canvas.cols) * 3, target);
    }
    return image;
}

// 在 (left, baseline) 处画文字；字号固定 0.45，线宽 1，保证两跑一致。
void draw_text(cv::Mat& canvas, int left, int baseline, const std::string& text,
               const Rgb& color) {
    if (text.empty()) {
        return;
    }
    cv::putText(canvas, text, cv::Point(left, baseline), cv::FONT_HERSHEY_SIMPLEX, 0.45,
                cv::Scalar(color.b, color.g, color.r), 1, cv::LINE_AA);
}

// 标签画在框左上角外侧；越界时下移/左移，保证不出画布（基线坐标）。
cv::Point label_origin(const cv::Size& canvas, const common::Rect& box,
                       const std::string& text) {
    int baseline = 0;
    const cv::Size size = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, 0.45, 1, &baseline);
    int left = box.x;
    int bottom = box.y - 2;   // 文字基线在框上方 2px
    if (bottom - size.height < 0) {
        bottom = box.y1() + size.height + 2;
    }
    if (bottom > canvas.height) {
        bottom = canvas.height;
    }
    if (left + size.width > canvas.width) {
        left = std::max(0, canvas.width - size.width);
    }
    return cv::Point(left, bottom);
}

}  // namespace

namespace detail {

const MeasureFrame* find_frame(const MeasureResult& result, int index) {
    for (const MeasureFrame& frame : result.frames) {
        if (frame.index == index) {
            return &frame;
        }
    }
    return nullptr;
}

std::string evidence_color(const std::string& kind) {
    // docs/spec/manual_review_spec.md §1.5（measure）+ §5 kind 枚举。
    if (kind == "tab_digit") {
        return "#F28C28";  // TAB 数字块：橙
    }
    if (kind == "tab_tie" || kind == "tie") {
        return "#00ACC1";  // 连音括号：青
    }
    if (kind == "tab_mute") {
        return "#8E24AA";  // 闷音 X：紫
    }
    return "#FFD400";  // 原因码 / 低置信：黄
}

namespace {

// 列中心线颜色：manual_review_spec 没有列定义，沿用 measure 层蓝色（与 skeleton 小节框同色系）。
constexpr const char* kColumnColor = "#40A9FF";

void draw_vertical_line(common::Image& image, int x, int y0, int y1, const Rgb& color) {
    if (x < 0 || x >= image.width) {
        return;
    }
    for (int y = std::max(0, y0); y <= std::min(image.height - 1, y1); ++y) {
        set_pixel(image, x, y, color);
    }
}

// 列中心线只画在 TAB 弦带内：y 范围 = 首根到末根 TAB 弦线（线位来自 MeasureFrame）。
void overlay_columns(const MeasureData& data, const MeasureFrame& frame, common::Image& image) {
    if (frame.tab_lines.size() < 2 || image.width <= 0) {
        return;
    }
    const int top = static_cast<int>(std::lround(frame.tab_lines.front()));
    const int bottom = static_cast<int>(std::lround(frame.tab_lines.back()));
    const Rgb color = rgb_of(kColumnColor);
    for (const TabColumn& column : data.columns) {
        const int x = static_cast<int>(std::lround(static_cast<double>(column.x_ratio) * image.width));
        draw_vertical_line(image, std::clamp(x, 0, image.width - 1), top, bottom, color);
    }
}

}  // namespace

void overlay_evidence(const MeasureData& data, common::Image& image) {
    // 证据自带 label（识别时生成）：这里只画框和字，不再重跑识别。
    for (const Evidence& evidence : data.evidence) {
        draw_rect(image, evidence.box, rgb_of(evidence_color(evidence.kind)));
    }
    if (image.empty()) {
        return;
    }
    cv::Mat canvas = image_to_bgr(image);
    for (const Evidence& evidence : data.evidence) {
        if (evidence.label.empty()) {
            continue;
        }
        const Rgb color = rgb_of(evidence_color(evidence.kind));
        const cv::Point origin = label_origin(canvas.size(), evidence.box, evidence.label);
        draw_text(canvas, origin.x, origin.y, evidence.label, color);
    }
    image = bgr_to_image(canvas);
}

bool write_result_json(const MeasureResult& result, const fs::path& path) {
    if (!path.parent_path().empty()) {
        std::error_code ignored;
        fs::create_directories(path.parent_path(), ignored);
    }
    std::ofstream stream(path, std::ios::binary);
    if (!stream) {
        return false;
    }
    stream << common::write_json_string(to_json(result)) << "\n";
    return static_cast<bool>(stream);
}

bool write_result_overlays(const MeasureResult& result, const fs::path& dir) {
    std::error_code ignored;
    fs::create_directories(dir, ignored);
    bool ok = true;
    for (const MeasureData& data : result.measures) {
        const MeasureFrame* frame = find_frame(result, data.index);
        if (frame == nullptr || frame->image.empty()) {
            ok = false;
            continue;
        }
        common::Image image = frame->image;  // 副本：底图 + 标注一起写出
        overlay_columns(data, *frame, image);
        overlay_evidence(data, image);
        const auto written = common::encode_png(image, dir / overlay_file_name(data.index));
        ok = ok && static_cast<bool>(written);
    }
    return ok;
}

// 全曲小节 contact：按小节原始宽度无损拼接，每行按实际长度排；单张过高时续写
// measures_contact_2.png、_3 ...。图上带每格标题（M<index>）。
bool write_result_contacts(const MeasureResult& result, const fs::path& dir) {
    constexpr int kMaxRowWidth = 2000;
    constexpr int kMaxPageHeight = 2400;
    constexpr int kGap = 6;
    constexpr int kPad = 8;
    constexpr int kCaptionHeight = 22;
    std::error_code ignored;
    fs::create_directories(dir, ignored);

    std::vector<const MeasureData*> sorted;
    sorted.reserve(result.measures.size());
    for (const MeasureData& data : result.measures) {
        sorted.push_back(&data);
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const MeasureData* left, const MeasureData* right) {
                         return left->index < right->index;
                     });

    struct Cell {
        int index{0};
        common::Image image;
        bool header_clipped{false};
        int multi_rest{1};
    };
    std::vector<Cell> cells;
    for (const MeasureData* data : sorted) {
        common::Image image;
        const auto decoded = common::decode_image(dir / overlay_file_name(data->index));
        if (decoded.ok() && !decoded.value().empty()) {
            image = decoded.value();
        } else {
            const MeasureFrame* frame = find_frame(result, data->index);
            if (frame == nullptr || frame->image.empty()) {
                continue;
            }
            image = frame->image;
        }
        Cell cell;
        cell.index = data->index;
        cell.image = std::move(image);
        const MeasureFrame* frame = find_frame(result, data->index);
        if (frame != nullptr) {
            cell.header_clipped = frame->header_clipped;
            cell.multi_rest = std::max(1, frame->multi_rest_count);
        }
        cells.push_back(std::move(cell));
    }
    if (cells.empty()) {
        return false;
    }

    struct Row {
        int width{0};
        int height{0};
        std::vector<std::size_t> cells;
    };
    std::vector<Row> rows;
    Row row;
    for (std::size_t index = 0; index < cells.size(); ++index) {
        const int width = cells[index].image.width;
        const int height = cells[index].image.height + kCaptionHeight;
        if (row.width > 0 && row.width + kGap + width > kMaxRowWidth) {
            rows.push_back(row);
            row = Row{};
        }
        row.width += (row.width > 0 ? kGap : 0) + width;
        row.height = std::max(row.height, height);
        row.cells.push_back(index);
    }
    rows.push_back(row);

    int page_index = 0;
    int row_index = 0;
    while (row_index < static_cast<int>(rows.size())) {
        int page_height = kPad * 2;
        int first_row = row_index;
        while (row_index < static_cast<int>(rows.size())) {
            const int next = rows[static_cast<std::size_t>(row_index)].height;
            const int extra = (row_index > first_row ? kGap : 0) + next;
            if (row_index > first_row && page_height + extra + kPad > kMaxPageHeight) {
                break;
            }
            page_height += extra;
            ++row_index;
        }
        int page_width = 0;
        for (int r = first_row; r < row_index; ++r) {
            page_width = std::max(page_width, rows[static_cast<std::size_t>(r)].width);
        }
        page_width += kPad * 2;
        cv::Mat page(page_height, page_width, CV_8UC3, cv::Scalar(255, 255, 255));
        int cursor_y = kPad;
        for (int r = first_row; r < row_index; ++r) {
            const Row& current = rows[static_cast<std::size_t>(r)];
            int cursor_x = kPad;
            for (const std::size_t cell_index : current.cells) {
                const Cell& cell = cells[cell_index];
                const cv::Mat source = image_to_bgr(cell.image);
                if (!source.empty() && cursor_x + source.cols <= page.cols &&
                    cursor_y + kCaptionHeight + source.rows <= page.rows) {
                    source.copyTo(page(cv::Rect(cursor_x, cursor_y + kCaptionHeight,
                                                source.cols, source.rows)));
                }
                std::string caption = "M" + std::to_string(cell.index);
                if (cell.multi_rest > 1) {
                    caption += " x" + std::to_string(cell.multi_rest);
                }
                if (cell.header_clipped) {
                    caption += " hdr";
                }
                // 边框颜色沿用 skeleton contact 的约定：蓝=普通格，橙=header 被裁，
                // 黄=多小节休止；caption 里同时写 hdr 方便对照。
                std::string border = "#40A9FF";
                if (cell.multi_rest > 1) {
                    border = "#FFD400";
                } else if (cell.header_clipped) {
                    border = "#F28C28";
                }
                const Rgb border_color = rgb_of(border);
                cv::rectangle(
                    page,
                    cv::Rect(cursor_x - 1, cursor_y - 1, cell.image.width + 2,
                             kCaptionHeight + cell.image.height + 2),
                    cv::Scalar(border_color.b, border_color.g, border_color.r), 1);
                draw_text(page, cursor_x + 2, cursor_y + 15, caption,
                          Rgb{0x00, 0x00, 0x00});
                cursor_x += cell.image.width + kGap;
            }
            cursor_y += current.height + kGap;
        }
        const std::string name =
            "measures_contact_" + std::to_string(page_index + 1) + ".png";
        if (!common::encode_png(bgr_to_image(page), dir / name)) {
            return false;
        }
        ++page_index;
    }
    return page_index > 0;
}

}  // namespace detail

void dump(const MeasureResult& result, const common::DumpOptions& options) {
    std::error_code ignored;
    fs::create_directories(options.dir, ignored);
    if (options.json) {
        (void)detail::write_result_json(result, options.dir / "measure.json");
    }
    if (options.images) {
        (void)detail::write_result_overlays(result, options.dir);
    }
}

}  // namespace aiaomr::measure