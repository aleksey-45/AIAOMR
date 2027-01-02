#include "internal/image.hpp"
#include "system/common.hpp"
#include "internal/system_detect.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace aiaomr::skeleton::detail {

namespace {

// 远隔 >1deg 空白的下一团墨只认“横括线横线”（仅向下）：8va/踏板括线在 staff 下方常与
// 符梁隔开一段空白，竖 tick 又稀疏（每行仅几像素），普通墨量门到不了横线。横线本身是连续
// 长横 run。T36 实测 10 单元/42 页/794 格：54 个被接收对象全是带 tick 的括线（run/格宽
// 0.573–0.932），非括线最大 0.385（宽弧），0.4–0.57 无对象 → 取 0.5 落在分离带内。
constexpr double kDetachedLineMinRunRatio = 0.5;

// 相对格宽、无绝对 px；普通符梁/连线隔着 1deg 空白不会出现。
bool row_has_long_horizontal_run(const Gray& gray, int x0, int x1, int y, double cut, int min_run) {
    int run = 0;
    for (int x = x0; x < x1; ++x) {
        if (static_cast<double>(gray.at(x, y)) < cut) {
            if (++run >= min_run) {
                return true;
            }
        } else {
            run = 0;
        }
    }
    return false;
}

} // namespace

// header 切线安全化：只允许切在“除谱线外没有任何墨迹”的空白列上。右缘落在墨迹里时向左
// 回退找空白列（<= max_back_px）；找不到空白列返回 0，调用方放弃裁剪——宁可不裁 header，
// 也不切到任何非谱线内容（首音符/符干/休止/加线）。
int safe_header_cut(const Gray& gray, int x, int x_min, int y0, int y1, double cut,
                    const std::vector<float>& line_ys, int max_back_px) {
    if (gray.empty() || x <= 0) {
        return 0;
    }
    const int top = std::clamp(y0, 0, gray.height - 1);
    const int bottom = std::clamp(y1, top + 1, gray.height);
    // header 切线/空白列沿用“线带几何行不算墨”：线行几何由实际上下沿求出，不写死 pad；
    // 只消费几何 spans（与 line_ink_mask().spans 同口径），不构建逐像素 erased mask。
    const std::vector<LineInkSpan> spans =
        line_ink_geometry_spans(gray, cut, 0, gray.width, line_ys);
    const std::vector<uint8_t> line_row = line_geometry_rows(gray.height, line_ys, spans);
    const auto column_has_ink = [&](int column) {
        for (int y = top; y < bottom; ++y) {
            if (line_row[static_cast<std::size_t>(y)] == 0 && gray.at(column, y) < cut) {
                return true;
            }
        }
        return false;
    };
    const int start_x = std::min(x, gray.width - 1);
    if (!column_has_ink(start_x)) {
        return start_x;
    }
    const int floor_x = std::max(std::clamp(x_min, 0, start_x), start_x - std::max(1, max_back_px));
    for (int candidate = start_x - 1; candidate >= floor_x; --candidate) {
        if (!column_has_ink(candidate)) {
            return candidate;
        }
    }
    return 0;
}

// 超高音符/符梁会伸出五线带：在该小节 x 区间内、上下各 cap 范围内找暗行，
// 把裁片纵向扩到能覆盖这些墨迹，避免符梁被切到框外。
common::Rect expand_box_to_ink(const Gray& gray, const common::Rect& box, double max_extend_deg,
                               float deg, int page_height, double cut, int y_min, int y_max) {
    if (gray.empty() || deg <= 0.0f) {
        return box;
    }
    const int x0 = std::clamp(box.x, 0, gray.width);
    const int x1 = std::clamp(box.x1(), 0, gray.width);
    if (x1 <= x0) {
        return box;
    }
    const int extend = std::max(1, static_cast<int>(std::lround(max_extend_deg * deg)));
    const int neighbor_gap = std::max(2, static_cast<int>(std::lround(0.5 * deg)));
    // 上下扩到相邻系统之前为止：不能把上一系统底部/下一系统顶部的内容切进来。
    // 相邻系统检测带可能部分重叠：轻微重叠时把扩边限制在邻居边界内（避免把上/下系统
    // 内容切进来）；重叠过大（检测带本身重叠严重）时退回原框，保证裁片不被压没。
    const int top_floor = y_min + neighbor_gap;
    int top_limit = std::max(0, std::max(top_floor, box.y - extend));
    if (top_floor < box.y1() - 1) {
        top_limit = std::min(top_limit, std::max(0, box.y1() - 2));
        top_limit = std::max(top_limit, top_floor);
    } else {
        top_limit = std::min(top_limit, box.y);
    }
    const int bottom_ceil = y_max - neighbor_gap;
    int bottom_limit = std::min(page_height, std::min(bottom_ceil, box.y1() + extend));
    if (bottom_ceil > box.y + 1) {
        bottom_limit = std::min(bottom_limit, std::max(box.y + 2, bottom_ceil));
    } else {
        bottom_limit = std::max(bottom_limit, box.y1());
    }
    // 容错优先：斜符梁在单行内只有几个像素也算墨迹。
    const int min_ink = std::max(2, (x1 - x0) / 80);
    const auto row_ink = [&gray, x0, x1, cut](int y) {
        int count = 0;
        for (int x = x0; x < x1; ++x) {
            count += gray.at(x, y) < cut ? 1 : 0;
        }
        return count;
    };
    // 从带边缘向外找同一团墨迹（符梁/符干可能连成一小片）：允许 <=4 行空白，
    // 一直扩到墨迹团的最外沿；遇到较大空白就停，避免吞到相邻系统。
    // 空白容差按 1.0deg 给足：高加线符头与五线带之间常隔 0.9–1.0deg 的空白（gallery bar82 实测
    // 15px）。
    const int kGapRows = std::max(6, static_cast<int>(std::lround(1.0 * deg)));
    // 下方括线：gap 超限后不立即 break，继续向下扫到 bottom_limit（邻系统 hard limit），只在
    // 遇到连续长横 run 时接收并恢复普通扫描。不向上放宽：上一系统挂在系统间 gap 里的括线不能
    // 被当前系统吸进来。
    // 2px 是光栅机械 floor，不参与判定；int((x1-x0)*0.5) 与整数 (x1-x0)/2 逐值等价（floor）。
    const int detached_line_min_run =
        std::max(2, static_cast<int>((x1 - x0) * kDetachedLineMinRunRatio));
    int y0 = box.y;
    int gap = 0;
    for (int y = box.y - 1; y >= top_limit; --y) {
        if (row_ink(y) >= min_ink) {
            y0 = y;
            gap = 0;
        } else if (++gap > kGapRows) {
            break;
        }
    }
    y0 = std::max(top_limit, y0 - 2);
    int y1 = box.y1();
    gap = 0;
    bool gap_exceeded = false;
    for (int y = box.y1(); y < bottom_limit; ++y) {
        if (!gap_exceeded && row_ink(y) >= min_ink) {
            y1 = y + 1;
            gap = 0;
        } else if (!gap_exceeded) {
            if (++gap > kGapRows) {
                gap_exceeded = true;
            }
        } else if (row_has_long_horizontal_run(gray, x0, x1, y, cut, detached_line_min_run)) {
            y1 = y + 1;
            gap = 0;
            gap_exceeded = false;
        }
    }
    y1 = std::min(bottom_limit, y1 + 2);
    const int top = std::max(top_limit, y0);
    const int bottom = std::min(bottom_limit, std::max(y1, top + 1));
    return common::Rect{box.x, top, box.width, std::max(0, bottom - top)};
}

namespace {

// 加线锚定：谱线外的细长水平墨迹（ledger line）是“有谱线外音符”的直接证据。
// 只认宽度 1.15–3.0deg、厚度 <= 0.20deg 的连续横线：符头的中段太厚、梁/谱线太长，
// 都会被这两个闸排除。找到最外侧加线后向上/下留 1.0deg（半格 + 半个符头 + margin）。
constexpr double kLedgerMaxGapDeg = 6.0;
constexpr double kLedgerPadDeg = 1.0;
constexpr double kLedgerMinWidthDeg = 1.15;
constexpr double kLedgerMaxWidthDeg = 3.0;
constexpr double kLedgerMaxThicknessDeg = 0.20;

bool row_has_ledger_run(const Gray& gray, int y, int x0, int x1, double cut, float deg) {
    if (gray.empty() || y < 0 || y >= gray.height || x1 <= x0) {
        return false;
    }
    const int min_width = std::max(4, static_cast<int>(std::lround(kLedgerMinWidthDeg * deg)));
    const int max_width =
        std::max(min_width + 1, static_cast<int>(std::lround(kLedgerMaxWidthDeg * deg)));
    const int max_thickness =
        std::max(2, static_cast<int>(std::lround(kLedgerMaxThicknessDeg * deg)));
    int run_start = -1;
    for (int x = x0; x <= x1; ++x) {
        const bool dark = x < x1 && gray.at(x, y) < cut;
        if (dark) {
            if (run_start < 0) {
                run_start = x;
            }
            continue;
        }
        if (run_start < 0) {
            continue;
        }
        const int width = x - run_start;
        if (width >= min_width && width <= max_width) {
            const int center = (run_start + x) / 2;
            int top = y;
            int bottom = y;
            while (top > 0 && gray.at(center, top - 1) < cut) {
                --top;
            }
            while (bottom + 1 < gray.height && gray.at(center, bottom + 1) < cut) {
                ++bottom;
            }
            if (bottom - top + 1 <= max_thickness) {
                return true;
            }
        }
        run_start = -1;
    }
    return false;
}

} // namespace

// 谱线外加线锚定的裁片上/下扩：从当前框向外找最外侧加线，再留一个“空格+符头”的余量。
// 与 expand_box_to_ink 的空白容差互补：不依赖“加线和五线带之间隔多少空白”，只看加线证据。
common::Rect expand_box_to_ledger(const Gray& gray, const common::Rect& box,
                                  const SystemCore& system, double cut, int y_min, int y_max) {
    if (gray.empty() || system.deg <= 0.0f) {
        return box;
    }
    const float deg = system.deg;
    const int x0 = std::clamp(box.x, 0, gray.width);
    const int x1 = std::clamp(box.x1(), 0, gray.width);
    if (x1 <= x0) {
        return box;
    }
    std::vector<const std::vector<float>*> staff_rows;
    for (const SystemRow& row : system.rows) {
        if (row.kind == RowKind::kStaff && row.lines.size() >= 2) {
            staff_rows.push_back(&row.lines);
        }
    }
    if (staff_rows.empty() && system.staff_lines.size() >= 2) {
        staff_rows.push_back(&system.staff_lines);
    }
    if (staff_rows.empty()) {
        return box;
    }
    const int neighbor_gap = std::max(2, static_cast<int>(std::lround(0.5 * deg)));
    const int top_floor = std::max(0, y_min + neighbor_gap);
    const int bottom_ceil = std::min(gray.height, (y_max > 0 ? y_max : gray.height) - neighbor_gap);
    const int search = std::max(1, static_cast<int>(std::lround(kLedgerMaxGapDeg * deg)));
    const int pad = std::max(1, static_cast<int>(std::lround(kLedgerPadDeg * deg)));
    int top = box.y;
    int bottom = box.y1();
    for (const std::vector<float>* lines : staff_rows) {
        const int staff_top = static_cast<int>(std::lround(lines->front()));
        const int staff_bottom = static_cast<int>(std::lround(lines->back()));
        const int up_limit = std::max(0, std::max(top_floor, staff_top - search));
        for (int y = std::min(box.y - 1, staff_top - 1); y >= up_limit; --y) {
            if (row_has_ledger_run(gray, y, x0, x1, cut, deg)) {
                top = std::min(top, y - pad);
            }
        }
        const int down_limit = std::min(gray.height, std::min(bottom_ceil, staff_bottom + search));
        for (int y = std::max(box.y1(), staff_bottom + 1); y < down_limit; ++y) {
            if (row_has_ledger_run(gray, y, x0, x1, cut, deg)) {
                bottom = std::max(bottom, y + pad);
            }
        }
    }
    top = (top_floor >= box.y) ? box.y : std::max(top_floor, top);
    bottom = (bottom_ceil <= box.y1()) ? box.y1() : std::min(bottom_ceil, bottom);
    return common::Rect{box.x, top, box.width, std::max(0, bottom - top)};
}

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
    if (system.staff_lines.empty() && system.tab_lines.empty()) {
        return 0;
    }
    const float top_line =
        system.staff_lines.empty() ? system.tab_lines.front() : system.staff_lines.front();
    const float bottom_line =
        system.tab_lines.empty() ? system.staff_lines.back() : system.tab_lines.back();
    const int y0 = std::max(0, static_cast<int>(std::lround(top_line - 0.5 * deg)));
    const int y1 =
        std::min(gray.height, static_cast<int>(std::lround(bottom_line + 0.5 * deg)) + 1);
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
    int last_ink = 0; // 距边缘的墨迹列偏移（1 起）；0=窗口内无墨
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
    return last_ink + 2; // 再多吃 2px，去掉线宽残边/抗锯齿
}

// header 裁除：系统首格 x0 提到 header（谱号/调号/拍号）右缘，其余格不动。
// 返回是否真的裁了。
bool clip_header(std::vector<common::Rect>& boxes, int header_right, int min_width_px) {
    if (boxes.empty() || header_right <= 0) {
        return false;
    }
    common::Rect& first = boxes.front();
    // header_right 已经过空白列吸附，不再额外加 pad（否则会切掉紧贴空白列的首个音符）。
    const int limit = first.x1() - std::max(4, static_cast<int>(first.width / 8));
    const int x0 = std::min(header_right, limit);
    if (x0 <= first.x) {
        return false;
    }
    first.width = first.x1() - x0;
    first.x = x0;
    // 拍号上下两个数字会被切成两根竖线，裁掉 header 后只剩一个极窄首格；
    // 它比下一格窄一个数量级，或窄于 min_measure_width_deg（如 5deg），不是小节，直接丢掉。
    if (boxes.size() > 1 &&
        (first.width * 5 < boxes[1].width || (min_width_px > 0 && first.width < min_width_px))) {
        boxes.erase(boxes.begin());
    }
    return true;
}

} // namespace aiaomr::skeleton::detail
