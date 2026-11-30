#include "internal.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::common::detail {

void draw_legend(cv::Mat& canvas, const std::vector<ReviewItem>& items) {
    std::vector<const ReviewItem*> shown;
    for (const auto& item : items) {
        if (item.label.empty()) {
            continue;
        }
        const bool duplicate =
            std::any_of(shown.begin(), shown.end(),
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
        cv::putText(
            canvas, shown[index]->label, cv::Point(pad + pad + row_h, top + row_h - baseline - 2),
            cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(255, 255, 255), thickness, cv::LINE_AA);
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
                cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(255, 255, 255), thickness, cv::LINE_AA);
}

} // namespace aiaomr::common::detail
