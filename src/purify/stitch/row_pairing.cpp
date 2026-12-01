#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

#include "row_model.hpp"

namespace aiaomr::purify::detail {
namespace {

// 相邻帧“画面重叠”得分（与 order.cpp 的 order_score 同口径，但先做行投影粗搜）：
// 1) 行墨迹投影做 1D 互相关，取几个候选重叠行数；
// 2) 每个候选用列抽样（保留原始行分辨率）算 2D NCC，取最大。
// 直接对行数做 2D 全搜索太贵；行投影能把候选缩到几个，且不受“按宽高等比缩放会抹平
// 谱线/音符”的影响。视频截图按捕获顺序相邻时内容连续 → 分高；乱序/反向 → 分低。
// 该判据不依赖 V 系统带检测是否成功（帧顶切在 TAB 的截图 V 带会错配）。

double frame_pair_overlap_score(const GrayImage& upper_small, const GrayImage& lower_small,
                                double min_overlap) {
    if (upper_small.empty() || lower_small.empty()) {
        return -1.0;
    }
    const int width = std::min(upper_small.width, lower_small.width);
    if (width < 2) {
        return -1.0;
    }
    const int upper_height = upper_small.height;
    const int lower_height = lower_small.height;
    const int short_side = std::min(upper_height, lower_height);
    const int min_rows =
        std::max(2, static_cast<int>(std::lround(min_overlap * static_cast<double>(short_side))));
    const int max_rows =
        std::min({upper_height - 1, lower_height - 1,
                  static_cast<int>(std::lround(0.95 * static_cast<double>(lower_height)))});
    if (max_rows < min_rows) {
        return -1.0;
    }
    const auto row_profile = [width](const GrayImage& image) {
        std::vector<double> profile(static_cast<std::size_t>(image.height), 0.0);
        for (int y = 0; y < image.height; ++y) {
            int dark = 0;
            for (int x = 0; x < width; ++x) {
                dark += image.at(x, y) < 200 ? 1 : 0;
            }
            profile[static_cast<std::size_t>(y)] = static_cast<double>(dark);
        }
        return profile;
    };
    const std::vector<double> upper_profile = row_profile(upper_small);
    const std::vector<double> lower_profile = row_profile(lower_small);
    struct Candidate {
        int rows{0};
        double profile_score{0.0};
    };
    std::vector<Candidate> candidates;
    candidates.reserve(static_cast<std::size_t>(max_rows - min_rows + 1));
    for (int rows = min_rows; rows <= max_rows; ++rows) {
        double cross = 0.0;
        double upper_energy = 0.0;
        double lower_energy = 0.0;
        for (int offset = 0; offset < rows; ++offset) {
            const double upper_value =
                upper_profile[static_cast<std::size_t>(upper_height - rows + offset)];
            const double lower_value = lower_profile[static_cast<std::size_t>(offset)];
            cross += upper_value * lower_value;
            upper_energy += upper_value * upper_value;
            lower_energy += lower_value * lower_value;
        }
        if (upper_energy < 1e-6 || lower_energy < 1e-6) {
            continue;
        }
        candidates.push_back(Candidate{rows, cross / std::sqrt(upper_energy * lower_energy)});
    }
    if (candidates.empty()) {
        return -1.0;
    }
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& first, const Candidate& second) {
                  return first.profile_score > second.profile_score;
              });
    double best = -2.0;
    constexpr int kMaxVerifyCandidates = 4;
    int verified = 0;
    std::vector<int> verified_rows;
    for (const Candidate& candidate : candidates) {
        // 相邻候选行数只差几行时只验一个，避免重复计算。
        bool near_existing = false;
        for (const int rows : verified_rows) {
            if (std::abs(rows - candidate.rows) <= 2) {
                near_existing = true;
                break;
            }
        }
        if (near_existing) {
            continue;
        }
        const double score = region_ncc(upper_small, upper_height - candidate.rows, lower_small, 0,
                                        width, candidate.rows);
        best = std::max(best, score);
        verified_rows.push_back(candidate.rows);
        ++verified;
        if (verified >= kMaxVerifyCandidates) {
            break;
        }
    }
    return best;
}
} // namespace

std::vector<int> estimate_frame_order(std::span<const common::Image> images, double min_overlap) {
    const int count = static_cast<int>(images.size());
    std::vector<int> order;
    order.reserve(images.size());
    if (count <= 0) {
        return order;
    }
    std::vector<GrayImage> smalls;
    smalls.reserve(images.size());
    for (const common::Image& image : images) {
        smalls.push_back(column_sample(to_gray(image), 96));
    }
    std::vector<double> scores(static_cast<std::size_t>(count) * static_cast<std::size_t>(count),
                               -1.0);
    for (int from = 0; from < count; ++from) {
        for (int to = 0; to < count; ++to) {
            if (from == to) {
                continue;
            }
            scores[static_cast<std::size_t>(from) * count + to] =
                frame_pair_overlap_score(smalls[static_cast<std::size_t>(from)],
                                         smalls[static_cast<std::size_t>(to)], min_overlap);
        }
    }
    const auto score = [&](int from, int to) {
        return scores[static_cast<std::size_t>(from) * count + to];
    };
    // 起点：最不像有前驱的帧（最大入边分数最小），同分取输入顺序靠前者。
    int start = 0;
    double start_incoming = 1e9;
    for (int candidate = 0; candidate < count; ++candidate) {
        double incoming = -1e9;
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
    std::vector<uint8_t> visited(static_cast<std::size_t>(count), false);
    int current = start;
    visited[static_cast<std::size_t>(current)] = true;
    order.push_back(current);
    while (static_cast<int>(order.size()) < count) {
        int best_next = -1;
        double best_score = -2.0;
        for (int candidate = 0; candidate < count; ++candidate) {
            if (visited[static_cast<std::size_t>(candidate)]) {
                continue;
            }
            const double candidate_score = score(current, candidate);
            if (candidate_score > best_score) {
                best_score = candidate_score;
                best_next = candidate;
            }
        }
        if (best_next < 0) {
            break;
        }
        visited[static_cast<std::size_t>(best_next)] = true;
        order.push_back(best_next);
        current = best_next;
    }
    return order;
}

// 帧重叠图：链边=内容顺序相邻帧（方向=捕获顺序），另加 band 重叠边；候选按图路径长度约束，
// 不用固定帧号窗口。方向证据来自内容顺序（estimate_frame_order），与输入文件名顺序无关。
std::vector<std::vector<int>> build_overlap_graph(const std::vector<FrameBands>& frames,
                                                  const std::vector<int>& frame_order) {
    const int count = static_cast<int>(frames.size());
    std::vector<std::vector<int>> adjacency(static_cast<std::size_t>(count));
    const auto add_edge = [&](int from, int to) {
        if (from == to) {
            return;
        }
        auto& edges = adjacency[static_cast<std::size_t>(from)];
        if (std::find(edges.begin(), edges.end(), to) == edges.end()) {
            edges.push_back(to);
        }
    };
    for (std::size_t position = 1; position < frame_order.size(); ++position) {
        const int from = frame_order[position - 1];
        const int to = frame_order[position];
        add_edge(from, to);
        add_edge(to, from);
    }
    for (int first = 0; first < count; ++first) {
        for (int second = first + 1; second < count; ++second) {
            if (overlap_band_count(frames[static_cast<std::size_t>(first)],
                                   frames[static_cast<std::size_t>(second)]) <= 0 &&
                frames[static_cast<std::size_t>(first)].bands.size() >= 2 &&
                frames[static_cast<std::size_t>(second)].bands.size() >= 2) {
                continue;
            }
            std::size_t first_position = frame_order.size();
            std::size_t second_position = frame_order.size();
            for (std::size_t index = 0; index < frame_order.size(); ++index) {
                if (frame_order[index] == first) {
                    first_position = index;
                }
                if (frame_order[index] == second) {
                    second_position = index;
                }
            }
            if (first_position < second_position) {
                add_edge(first, second);
                add_edge(second, first);
            } else if (second_position < first_position) {
                add_edge(second, first);
                add_edge(first, second);
            }
        }
    }
    return adjacency;
}

std::vector<std::vector<int>> graph_distances(const std::vector<std::vector<int>>& adjacency) {
    const int count = static_cast<int>(adjacency.size());
    constexpr int kInf = 1 << 20;
    std::vector<std::vector<int>> distances(
        static_cast<std::size_t>(count), std::vector<int>(static_cast<std::size_t>(count), kInf));
    for (int source = 0; source < count; ++source) {
        std::vector<int> queue;
        queue.push_back(source);
        distances[static_cast<std::size_t>(source)][static_cast<std::size_t>(source)] = 0;
        for (std::size_t head = 0; head < queue.size(); ++head) {
            const int current = queue[head];
            for (const int next : adjacency[static_cast<std::size_t>(current)]) {
                if (distances[static_cast<std::size_t>(source)][static_cast<std::size_t>(next)] >
                    distances[static_cast<std::size_t>(source)][static_cast<std::size_t>(current)] +
                        1) {
                    distances[static_cast<std::size_t>(source)][static_cast<std::size_t>(next)] =
                        distances[static_cast<std::size_t>(source)]
                                 [static_cast<std::size_t>(current)] +
                        1;
                    queue.push_back(next);
                }
            }
        }
    }
    return distances;
}
} // namespace aiaomr::purify::detail
