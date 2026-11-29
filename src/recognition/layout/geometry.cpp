#include "geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <opencv2/imgproc.hpp>

namespace aiaomr::recognition::internal {
namespace {

// 分析图长边：块高至少 20 px，2048 足够；只用行投影，代价很小。
constexpr int kAnalysisMaxSide = 4096;
// 谱线行判据：该行墨迹不少于分析宽度的这个比例。
constexpr double kLineInkFraction = 0.25;
// 线宽合并：连续 line row 超过这么多行视为文字/涂黑，不算谱线。
constexpr int kMaxLineThickness = 3;
// 块内线距上限：相对于基准线距的倍数；五线块内 1 倍，TAB 块内约 1.4 倍。
constexpr double kBlockGapFactor = 1.7;
// 一个块至少这么多根线才可信。
constexpr int kMinBlockLines = 3;
// TAB 块判据：弦距不少于基准线距的这个倍数（P 页约 1.4）。
constexpr double kTabSpacingFactor = 1.20;
// 基准线距取 gap 分布的这个分位：取低分位，避免五线没检出时把基准抬到 TAB 弦距。
constexpr double kBaseGapQuantile = 0.20;
// 返回值的物理范围（原图 px）。
constexpr double kMinNativeHeightPx = 6.0;
constexpr double kMaxNativeHeightPx = 4000.0;

int otsu_threshold(const cv::Mat& gray) {
    std::size_t histogram[256] = {0};
    for (int y = 0; y < gray.rows; ++y) {
        const uint8_t* row = gray.ptr<uint8_t>(y);
        for (int x = 0; x < gray.cols; ++x) {
            ++histogram[row[x]];
        }
    }
    double total = 0.0;
    double sum_all = 0.0;
    for (int index = 0; index < 256; ++index) {
        total += static_cast<double>(histogram[index]);
        sum_all += static_cast<double>(index) * static_cast<double>(histogram[index]);
    }
    double weight_back = 0.0;
    double sum_back = 0.0;
    double best_variance = -1.0;
    int best = 0;
    for (int threshold = 0; threshold < 256; ++threshold) {
        weight_back += static_cast<double>(histogram[threshold]);
        if (weight_back <= 0.0 || weight_back >= total) {
            continue;
        }
        sum_back += static_cast<double>(threshold) * static_cast<double>(histogram[threshold]);
        const double mean_back = sum_back / weight_back;
        const double mean_fore = (sum_all - sum_back) / (total - weight_back);
        const double variance = weight_back * (total - weight_back) *
                                (mean_back - mean_fore) * (mean_back - mean_fore);
        if (variance > best_variance) {
            best_variance = variance;
            best = threshold;
        }
    }
    return best + 1;
}

// 转灰度并按面积平均降采样：直接按步长抽样会把 1~2 px 的谱线整根漏掉。
bool make_analysis_gray(const common::Image& image, cv::Mat* out, double* scale) {
    if (image.empty()) {
        return false;
    }
    cv::Mat gray;
    if (image.channels == 3) {
        const cv::Mat rgb(image.height, image.width, CV_8UC3,
                          const_cast<uint8_t*>(image.pixels.data()));
        cv::cvtColor(rgb, gray, cv::COLOR_RGB2GRAY);
    } else {
        gray = cv::Mat(image.height, image.width, CV_8UC1,
                       const_cast<uint8_t*>(image.pixels.data()));
    }
    const int longest = std::max(image.width, image.height);
    const double factor = std::min(1.0, static_cast<double>(kAnalysisMaxSide) /
                                            static_cast<double>(std::max(1, longest)));
    if (factor >= 1.0) {
        *out = gray;
        *scale = 1.0;
        return true;
    }
    const int width = std::max(1, static_cast<int>(std::lround(image.width * factor)));
    const int height = std::max(1, static_cast<int>(std::lround(image.height * factor)));
    cv::resize(gray, *out, cv::Size(width, height), 0.0, 0.0, cv::INTER_AREA);
    *scale = static_cast<double>(width) / static_cast<double>(image.width);
    return true;
}

struct LineRow {
    double center{0.0};
    int left{0};
    int right{0};
};

struct LineBlock {
    double top{0.0};
    double bottom{0.0};
    int line_count{0};
    double spacing{0.0};
    bool tab{false};
    int left{0};
    int right{0};
};

struct PageLines {
    double scale{1.0};
    double base_gap{0.0};
    std::vector<LineBlock> blocks;
    bool ok{false};
};

// 行投影找“长横线”，按块内线距把线切成五线块/TAB 块；块的高/宽用于行结构与缩放下限。
PageLines detect_page_lines(const common::Image& image) {
    PageLines page;
    cv::Mat gray;
    if (!make_analysis_gray(image, &gray, &page.scale) || gray.empty() || gray.cols < 8) {
        return page;
    }
    const int threshold = otsu_threshold(gray);
    const int line_cut =
        std::max(2, static_cast<int>(std::lround(kLineInkFraction * gray.cols)));

    // 1. 长横线所在行：谱线只占 1~3 行，合并成线中心并量左右墨迹范围。
    std::vector<LineRow> lines;
    int run_start = -1;
    int run_rows = 0;
    for (int y = 0; y <= gray.rows; ++y) {
        int ink = 0;
        if (y < gray.rows) {
            const uint8_t* row = gray.ptr<uint8_t>(y);
            for (int x = 0; x < gray.cols; ++x) {
                if (static_cast<int>(row[x]) < threshold) {
                    ++ink;
                }
            }
        }
        const bool is_line = y < gray.rows && ink >= line_cut;
        if (is_line) {
            if (run_start < 0) {
                run_start = y;
                run_rows = 0;
            }
            ++run_rows;
            if (run_rows > kMaxLineThickness) {
                run_start = -1;   // 过厚：文字/涂黑，不是谱线
            }
            continue;
        }
        if (run_start >= 0) {
            LineRow line;
            line.center = static_cast<double>(run_start) +
                          static_cast<double>(run_rows - 1) / 2.0;
            line.left = gray.cols;
            line.right = -1;
            for (int row_index = run_start; row_index < run_start + run_rows; ++row_index) {
                const uint8_t* row = gray.ptr<uint8_t>(row_index);
                for (int x = 0; x < gray.cols; ++x) {
                    if (static_cast<int>(row[x]) < threshold) {
                        line.left = std::min(line.left, x);
                        line.right = std::max(line.right, x);
                    }
                }
            }
            if (line.right >= line.left) {
                lines.push_back(line);
            }
            run_start = -1;
        }
    }
    if (lines.size() < static_cast<std::size_t>(kMinBlockLines)) {
        return page;
    }

    // 2. 基准线距：gap 的低分位（五线间距；五线没检出时落在 TAB 弦距上）。
    std::vector<double> gap_values;
    gap_values.reserve(lines.size());
    for (std::size_t index = 1; index < lines.size(); ++index) {
        const double gap = lines[index].center - lines[index - 1].center;
        if (gap >= 2.0 && gap <= 400.0) {
            gap_values.push_back(gap);
        }
    }
    if (gap_values.empty()) {
        return page;
    }
    std::sort(gap_values.begin(), gap_values.end());
    const std::size_t low_index = std::max<std::size_t>(
        0, static_cast<std::size_t>(
               static_cast<double>(gap_values.size() - 1) * kBaseGapQuantile));
    page.base_gap = gap_values[low_index];
    if (page.base_gap <= 0.0) {
        return page;
    }

    // 3. 按“块内线距 ≤ 1.7 × 基准”切块：五线块与 TAB 块各自成块，块间空白更大。
    std::vector<LineBlock> blocks;
    LineBlock current;
    current.top = current.bottom = lines.front().center;
    current.line_count = 1;
    current.left = lines.front().left;
    current.right = lines.front().right;
    const auto flush = [&blocks](LineBlock& block) {
        if (block.line_count >= kMinBlockLines) {
            block.spacing = (block.bottom - block.top) /
                            static_cast<double>(block.line_count - 1);
            blocks.push_back(block);
        }
    };
    for (std::size_t index = 1; index < lines.size(); ++index) {
        const double gap = lines[index].center - lines[index - 1].center;
        if (gap <= kBlockGapFactor * page.base_gap) {
            current.bottom = lines[index].center;
            ++current.line_count;
            current.left = std::min(current.left, lines[index].left);
            current.right = std::max(current.right, lines[index].right);
        } else {
            flush(current);
            current = LineBlock{};
            current.top = current.bottom = lines[index].center;
            current.line_count = 1;
            current.left = lines[index].left;
            current.right = lines[index].right;
        }
    }
    flush(current);
    if (blocks.empty()) {
        return page;
    }
    for (LineBlock& block : blocks) {
        block.tab = block.spacing >= kTabSpacingFactor * page.base_gap;
    }
    page.blocks = std::move(blocks);
    page.ok = true;
    return page;
}

// 块高按“间距 × 间距个数”归一，不用首末线跨度：少检出一根线时跨度会少一个间距。
double block_height(const LineBlock& block) {
    if (block.tab) {
        const int gaps = block.line_count >= 4 ? block.line_count - 1 : 3;
        return block.spacing * static_cast<double>(gaps);
    }
    return block.spacing * 4.0;
}

}  // namespace

int estimate_min_tab_band_px(const common::Image& image) {
    const PageLines page = detect_page_lines(image);
    if (!page.ok) {
        return 0;
    }
    // 优先取 TAB 块，没有 TAB 再回退五线块；同类取最小（最不利的系统）。
    double best = -1.0;
    for (const LineBlock& block : page.blocks) {
        if (block.tab && (best < 0.0 || block_height(block) < best)) {
            best = block_height(block);
        }
    }
    if (best < 0.0) {
        for (const LineBlock& block : page.blocks) {
            if (best < 0.0 || block_height(block) < best) {
                best = block_height(block);
            }
        }
    }
    const double native = best / page.scale;
    if (!(native >= kMinNativeHeightPx) || native > kMaxNativeHeightPx) {
        return 0;
    }
    return static_cast<int>(std::lround(native));
}


}  // namespace aiaomr::recognition::internal

