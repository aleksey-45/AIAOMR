#include "order.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

#include "../internal/image_ops.hpp"
#include "../internal/page_ops.hpp"
#include "overlap.hpp"

namespace aiaomr::purify::detail {
namespace {

// 帧序打分用很窄的缩略图：只需区分“谁在谁上面”，不追求像素级重叠。
constexpr int kOrderSampleWidth = 96;
// 帧数很多时只比较邻近窗口，避免 O(n^2) 全矩阵在 64 帧时过慢。
constexpr std::size_t kFullMatrixLimit = 16;
constexpr int kOrderWindow = 8;
// 链式顺序相对原顺序的最小提升（NCC 单位），低于此认为歧义、保持原顺序。
constexpr double kMinReorderGain = 0.05;
// 去重：重叠比例 > 0.98 且匹配分数够高才丢弃后帧。
constexpr double kDuplicateOverlap = 0.98;
constexpr double kDuplicateCandidate = 0.95;
constexpr double kDuplicateScore = 0.85;

double order_score(const GrayImage& upper, const GrayImage& lower, double min_overlap) {
    if (upper.empty() || lower.empty()) {
        return -1.0;
    }
    const int width = std::min({upper.width, lower.width, kOrderSampleWidth});
    if (width < 2) {
        return -1.0;
    }
    const GrayImage upper_small = resize_gray_to_width(upper, width);
    const GrayImage lower_small = resize_gray_to_width(lower, width);
    const int short_side = std::min(upper_small.height, lower_small.height);
    const int min_rows =
        std::max(2, static_cast<int>(std::lround(min_overlap * static_cast<double>(short_side))));
    const int max_rows = std::min(
        {(upper_small.height - 1), (lower_small.height - 1),
         static_cast<int>(std::lround(0.95 * static_cast<double>(lower_small.height)))});
    if (max_rows < min_rows) {
        return -1.0;
    }
    double best_score = -2.0;
    for (int rows = min_rows; rows <= max_rows; ++rows) {
        const double score = region_ncc(upper_small, upper_small.height - rows, lower_small, 0,
                                        width, rows);
        best_score = std::max(best_score, score);
    }
    return best_score;
}

bool near_duplicate(const GrayImage& upper, const GrayImage& lower, double min_overlap) {
    if (upper.empty() || lower.empty()) {
        return false;
    }
    // 先比对顶对齐相似度：完全重复/几乎不滚动的帧直接判重，避免周期内容让重叠搜索跑偏。
    if (frame_similarity(upper, lower) > kDuplicateOverlap) {
        return true;
    }
    const int short_side = std::min(upper.height, lower.height);
    if (short_side <= 0) {
        return false;
    }
    const OverlapMatch coarse = match_vertical(upper, lower, min_overlap, 0.999, false);
    if (coarse.rows <= 0 ||
        static_cast<double>(coarse.rows) < kDuplicateCandidate * short_side) {
        return false;
    }
    const OverlapMatch fine = match_vertical(upper, lower, min_overlap, 0.999, true);
    return fine.rows > 0 && static_cast<double>(fine.rows) > kDuplicateOverlap * short_side &&
           fine.score > kDuplicateScore;
}

}  // namespace

FrameOrderResult order_and_dedupe(std::span<const common::Image> images,
                                  const PurifyOptions& options, bool reorder) {
    FrameOrderResult result;
    const int count = static_cast<int>(images.size());
    if (count <= 0) {
        return result;
    }
    std::vector<GrayImage> grays(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        grays[static_cast<std::size_t>(index)] = to_gray(images[static_cast<std::size_t>(index)]);
    }
    std::vector<int> identity(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index) {
        identity[static_cast<std::size_t>(index)] = index;
    }
    result.order = identity;
    if (count == 1) {
        return result;
    }
    const double min_overlap = effective_min_overlap(options.min_overlap);
    std::vector<int> order = identity;
    if (reorder) {
        const bool full_matrix = static_cast<std::size_t>(count) <= kFullMatrixLimit;
        const auto allowed = [&](int from, int to) {
            if (from == to) {
                return false;
            }
            return full_matrix || std::abs(from - to) <= kOrderWindow;
        };
        std::vector<double> scores(static_cast<std::size_t>(count) *
                                       static_cast<std::size_t>(count),
                                   -1.0);
        for (int from = 0; from < count; ++from) {
            for (int to = 0; to < count; ++to) {
                if (!allowed(from, to)) {
                    continue;
                }
                scores[static_cast<std::size_t>(from) * count + to] =
                    order_score(grays[static_cast<std::size_t>(from)],
                                grays[static_cast<std::size_t>(to)], min_overlap);
            }
        }
        const auto score = [&](int from, int to) {
            return scores[static_cast<std::size_t>(from) * count + to];
        };
        // 起点：最不可能有前驱的帧（最大入边分数最小），同分取原顺序靠前者。
        int start = 0;
        double start_incoming = std::numeric_limits<double>::infinity();
        for (int candidate = 0; candidate < count; ++candidate) {
            double incoming = -std::numeric_limits<double>::infinity();
            for (int from = 0; from < count; ++from) {
                if (from != candidate) {
                    incoming = std::max(incoming, score(from, candidate));
                }
            }
            if (incoming < start_incoming) {
                start_incoming = incoming;
                start = candidate;
            }
        }
        std::vector<int> chain;
        chain.reserve(static_cast<std::size_t>(count));
        std::vector<uint8_t> visited(static_cast<std::size_t>(count), false);
        int current = start;
        visited[static_cast<std::size_t>(current)] = true;
        chain.push_back(current);
        while (static_cast<int>(chain.size()) < count) {
            int best_next = -1;
            double best_next_score = -std::numeric_limits<double>::infinity();
            for (int candidate = 0; candidate < count; ++candidate) {
                if (visited[static_cast<std::size_t>(candidate)]) {
                    continue;
                }
                const double candidate_score = score(current, candidate);
                if (candidate_score > best_next_score) {
                    best_next_score = candidate_score;
                    best_next = candidate;
                }
            }
            if (best_next < 0) {
                break;
            }
            visited[static_cast<std::size_t>(best_next)] = true;
            chain.push_back(best_next);
            current = best_next;
        }
        double identity_score = 0.0;
        for (int index = 0; index + 1 < count; ++index) {
            identity_score += score(index, index + 1);
        }
        double chain_score = 0.0;
        for (std::size_t index = 0; index + 1 < chain.size(); ++index) {
            chain_score += score(chain[index], chain[index + 1]);
        }
        if (chain == identity) {
            order = identity;
        } else if (chain_score >
                   identity_score + kMinReorderGain * static_cast<double>(count - 1)) {
            order = chain;
        } else {
            result.ambiguous = true;
            PurifyWarning warning;
            warning.code = "frame_order_ambiguous";
            warning.message = "overlap-based order is not clearly better; kept input order";
            warning.where = std::nullopt;
            result.warnings.push_back(std::move(warning));
            order = identity;
        }
    }

    // 相邻去重：重叠 > 0.98 丢“后帧”（按输入顺序较晚者）。
    std::vector<int> kept;
    kept.reserve(order.size());
    for (const int index : order) {
        if (!kept.empty()) {
            const int previous = kept.back();
            const int later = std::max(previous, index);
            const int earlier = std::min(previous, index);
            if (near_duplicate(grays[static_cast<std::size_t>(earlier)],
                               grays[static_cast<std::size_t>(later)], min_overlap)) {
                ++result.dropped_frames;
                continue;
            }
        }
        kept.push_back(index);
    }
    result.order = kept.empty() ? order : kept;
    return result;
}

}  // namespace aiaomr::purify::detail
