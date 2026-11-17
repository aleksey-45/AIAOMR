#include "review_draw.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::common::detail {
namespace {

cv::Scalar parse_hex_color(std::string_view hex) {
    if (!hex.empty() && hex.front() == '#') {
        hex.remove_prefix(1);
    }
    if (hex.size() != 6) {
        return cv::Scalar(255, 255, 255);
    }
    const auto channel = [&hex](int offset) {
        return static_cast<double>(std::stoi(std::string(hex.substr(offset, 2)), nullptr, 16));
    };
    const double red = channel(0);
    const double green = channel(2);
    const double blue = channel(4);
    return cv::Scalar(blue, green, red);
}

double font_scale_for(const cv::Mat& canvas) {
    const double short_side = static_cast<double>(std::min(canvas.cols, canvas.rows));
    return std::clamp(short_side * 0.012 / 30.0, 0.4, 1.2);
}

int line_width_for(const cv::Mat& canvas) {
    const int short_side = std::min(canvas.cols, canvas.rows);
    return std::clamp(short_side / 1000 + 1, 1, 3);
}

void draw_filled_rect(cv::Mat& canvas, const cv::Rect& rect, const cv::Scalar& color,
                      double alpha) {
    const cv::Rect clipped = rect & cv::Rect(0, 0, canvas.cols, canvas.rows);
    if (clipped.empty()) {
        return;
    }
    cv::Mat region = canvas(clipped);
    cv::Mat overlay = region.clone();
    overlay.setTo(color);
    cv::addWeighted(overlay, alpha, region, 1.0 - alpha, 0.0, region);
}

void draw_text_box(cv::Mat& canvas, int x, int y, const std::string& text,
                   const cv::Scalar& color) {
    if (text.empty()) {
        return;
    }
    const double scale = font_scale_for(canvas);
    const int thickness = std::max(1, line_width_for(canvas) - 1);
    int baseline = 0;
    const cv::Size size =
        cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, scale, thickness, &baseline);
    const int pad = 3;
    const int box_w = size.width + pad * 2;
    const int box_h = size.height + baseline + pad * 2;
    const int left = std::clamp(x, 0, std::max(0, canvas.cols - box_w));
    const int top = std::clamp(y - box_h, 0, std::max(0, canvas.rows - box_h));
    cv::rectangle(canvas, cv::Rect(left, top, box_w, box_h), cv::Scalar(0, 0, 0), cv::FILLED);
    cv::putText(canvas, text, cv::Point(left + pad, top + pad + size.height),
                cv::FONT_HERSHEY_SIMPLEX, scale, color, thickness, cv::LINE_AA);
}

void draw_dashed_line(cv::Mat& canvas, cv::Point from, cv::Point to, const cv::Scalar& color,
                      int thickness, int dash = 12) {
    if (from.y == to.y) {
        for (int x = std::min(from.x, to.x); x < std::max(from.x, to.x); x += dash * 2) {
            cv::line(canvas, cv::Point(x, from.y),
                     cv::Point(std::min(x + dash, std::max(from.x, to.x)), from.y), color,
                     thickness, cv::LINE_AA);
        }
        return;
    }
    cv::line(canvas, from, to, color, thickness, cv::LINE_AA);
}

void draw_item(cv::Mat& canvas, const ReviewItem& item) {
    const cv::Scalar color = parse_hex_color(item.color);
    const int thickness = line_width_for(canvas);
    const cv::Rect box(item.bbox.x, item.bbox.y, item.bbox.width, item.bbox.height);
    const cv::Rect clipped = box & cv::Rect(0, 0, canvas.cols, canvas.rows);
    const bool has_box = !clipped.empty();

    if (item.kind == "mask") {
        if (has_box) {
            draw_filled_rect(canvas, clipped, color, 0.30);
            cv::rectangle(canvas, clipped, color, 1, cv::LINE_AA);
        }
    } else if (item.kind == "seam") {
        draw_dashed_line(canvas, cv::Point(clipped.x, clipped.y),
                         cv::Point(clipped.br().x, clipped.y), color, std::max(2, thickness));
    } else if (item.kind == "abstain") {
        cv::rectangle(canvas, clipped, color, thickness + 1, cv::LINE_AA);
        cv::line(canvas, clipped.tl(), clipped.br(), color, thickness + 1, cv::LINE_AA);
        cv::line(canvas, cv::Point(clipped.br().x, clipped.y),
                 cv::Point(clipped.x, clipped.br().y), color, thickness + 1, cv::LINE_AA);
    } else if (item.kind == "dropped_frame") {
        cv::rectangle(canvas, clipped, color, std::max(3, thickness + 1), cv::LINE_AA);
    } else if (has_box && (item.kind == "content" || item.kind == "crop" ||
                           item.kind == "measure" || item.kind == "system")) {
        cv::rectangle(canvas, clipped, color, std::max(2, thickness), cv::LINE_AA);
    }

    if (!item.label.empty()) {
        draw_text_box(canvas, item.bbox.x, item.bbox.y, item.label, color);
    }
}

void draw_legend(cv::Mat& canvas, const std::vector<ReviewItem>& items) {
    std::vector<const ReviewItem*> shown;
    for (const auto& item : items) {
        if (item.label.empty()) {
            continue;
        }
        const bool duplicate = std::any_of(
            shown.begin(), shown.end(),
            [&item](const ReviewItem* other) { return other->label == item.label; });
        if (!duplicate) {
            shown.push_back(&item);
        }
        if (shown.size() >= 6) {
            break;
        }
    }
    if (shown.empty()) {
        return;
    }
    const double scale = font_scale_for(canvas) * 0.9;
    const int thickness = 1;
    int baseline = 0;
    const cv::Size sample =
        cv::getTextSize("Ag", cv::FONT_HERSHEY_SIMPLEX, scale, thickness, &baseline);
    const int row_h = sample.height + baseline + 8;
    const int pad = 6;
    int max_w = 0;
    for (const auto* item : shown) {
        const cv::Size size =
            cv::getTextSize(item->label, cv::FONT_HERSHEY_SIMPLEX, scale, thickness, &baseline);
        max_w = std::max(max_w, size.width);
    }
    const int box_w = max_w + row_h + pad * 3;
    const int box_h = static_cast<int>(shown.size()) * row_h + pad * 2;
    cv::rectangle(canvas, cv::Rect(pad, pad, box_w, box_h), cv::Scalar(0, 0, 0), cv::FILLED);
    for (std::size_t index = 0; index < shown.size(); ++index) {
        const int top = pad + pad + static_cast<int>(index) * row_h;
        cv::rectangle(canvas, cv::Rect(pad + pad, top + 2, row_h - 8, row_h - 8),
                      parse_hex_color(shown[index]->color), cv::FILLED);
        cv::putText(canvas, shown[index]->label,
                    cv::Point(pad + pad + row_h, top + row_h - baseline - 2),
                    cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(255, 255, 255), thickness,
                    cv::LINE_AA);
    }
}

void draw_footer(cv::Mat& canvas, const std::string& footer) {
    if (footer.empty()) {
        return;
    }
    const double scale = font_scale_for(canvas) * 0.8;
    const int thickness = 1;
    int baseline = 0;
    const cv::Size size =
        cv::getTextSize(footer, cv::FONT_HERSHEY_SIMPLEX, scale, thickness, &baseline);
    const int pad = 4;
    const int strip_h = size.height + baseline + pad * 2;
    const int top = canvas.rows - strip_h;
    cv::rectangle(canvas, cv::Rect(0, top, size.width + pad * 2, strip_h), cv::Scalar(0, 0, 0),
                  cv::FILLED);
    cv::putText(canvas, footer, cv::Point(pad, canvas.rows - baseline - pad),
                cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(255, 255, 255), thickness,
                cv::LINE_AA);
}

}  // namespace

cv::Mat render_review_page(const ReviewPage& page, double scale) {
    cv::Mat rgb(page.image.height, page.image.width,
                page.image.channels == 3 ? CV_8UC3 : CV_8UC1,
                const_cast<uint8_t*>(page.image.pixels.data()));
    cv::Mat canvas;
    if (page.image.channels == 3) {
        cv::cvtColor(rgb, canvas, cv::COLOR_RGB2BGR);
    } else {
        cv::cvtColor(rgb, canvas, cv::COLOR_GRAY2BGR);
    }
    if (scale < 1.0) {
        cv::resize(canvas, canvas,
                   cv::Size(std::max(1, static_cast<int>(canvas.cols * scale)),
                            std::max(1, static_cast<int>(canvas.rows * scale))),
                   0.0, 0.0, cv::INTER_AREA);
    }
    const auto scaled_item = [scale](const ReviewItem& item) {
        ReviewItem out = item;
        out.bbox = Rect{static_cast<int>(std::lround(item.bbox.x * scale)),
                        static_cast<int>(std::lround(item.bbox.y * scale)),
                        static_cast<int>(std::lround(item.bbox.width * scale)),
                        static_cast<int>(std::lround(item.bbox.height * scale))};
        return out;
    };
    for (const auto& item : page.items) {
        draw_item(canvas, scaled_item(item));
    }
    if (page.draw_legend) {
        draw_legend(canvas, page.items);
    }
    draw_footer(canvas, page.footer);
    return canvas;
}

}  // namespace aiaomr::common::detail
