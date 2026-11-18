#include "../internal.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace aiaomr::skeleton::detail {

// 裁片纵向（上下）外扩 margin_deg；横向不外扩（左右边界装饰在 crop_box 里裁掉）。
common::Rect expand_box_vertical(const common::Rect& box, double margin_deg, float deg,
                                 int page_height) {
    const int margin = std::max(1, static_cast<int>(std::lround(margin_deg * deg)));
    const int y0 = std::max(0, box.y - margin);
    const int y1 = std::min(page_height, box.y1() + margin);
    return common::Rect{box.x, y0, box.width, std::max(0, y1 - y0)};
}

int decoration_trim_px(const Gray& gray, double cut, const SystemCore& system, int edge_x,
                        int direction, double max_trim_deg) {
    if (gray.empty() || system.deg <= 0.0f) {
        return 0;
    }
    const double deg = system.deg;
    const int y0 = std::max(0, static_cast<int>(std::lround(system.staff_lines.front() - 0.5 * deg)));
    const int y1 = std::min(gray.height,
                            static_cast<int>(std::lround(system.tab_lines.back() + 0.5 * deg)) + 1);
    std::vector<int> line_rows;
    for (const float line_y : system.staff_lines) {
        line_rows.push_back(static_cast<int>(std::lround(line_y)));
    }
    for (const float line_y : system.tab_lines) {
        line_rows.push_back(static_cast<int>(std::lround(line_y)));
    }
    const auto is_line_row = [&line_rows](int y) {
        for (const int line : line_rows) {
            if (std::abs(y - line) <= 1) {
                return true;
            }
        }
        return false;
    };
    const int window = std::max(2, static_cast<int>(std::lround(max_trim_deg * deg)));
    const int gap = std::max(2, static_cast<int>(std::lround(0.25 * deg)));
    if (y1 <= y0 || window < gap) {
        return 0;
    }
    int last_ink = 0;  // 距边缘的墨迹列偏移（1 起）；0=窗口内无墨
    for (int offset = 1; offset <= window; ++offset) {
        const int x = edge_x + direction * offset;
        if (x < 0 || x >= gray.width) {
            break;
        }
        for (int y = y0; y < y1; ++y) {
            // 跳过五线/TAB 弦线那几行：横线穿过所有列，会把边界窗口全部算成"有墨"。
            if (is_line_row(y)) {
                continue;
            }
            if (static_cast<double>(gray.at(x, y)) < cut) {
                last_ink = offset;
                break;
            }
        }
    }
    if (last_ink == 0) {
        return 0;
    }
    // 只有当装饰墨迹之后仍有空白间隔（内容还在更里面）才裁；内容紧贴窗口末尾时不动，
    // 宁可不裁也不切到内容。
    if (last_ink + gap >= window) {
        return 0;
    }
    return last_ink + 2;  // 再多吃 2px，去掉线宽残边/抗锯齿
}

// header 裁除：系统首格 x0 提到 header（谱号/调号/拍号）右缘，其余格不动。
// 返回是否真的裁了。
bool clip_header(std::vector<common::Rect>& boxes, int header_right, float deg) {
    if (boxes.empty() || header_right <= 0) {
        return false;
    }
    common::Rect& first = boxes.front();
    const int pad = std::max(2, static_cast<int>(std::lround(0.2 * deg)));
    const int limit = first.x1() - std::max(4, static_cast<int>(first.width / 8));
    const int x0 = std::min(header_right + pad, limit);
    if (x0 <= first.x) {
        return false;
    }
    first.width = first.x1() - x0;
    first.x = x0;
    return true;
}

}  // namespace aiaomr::skeleton::detail
