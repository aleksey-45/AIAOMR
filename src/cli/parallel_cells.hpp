#pragma once

// CLI 内部：按显示格并行的小工具。只用于格与格之间没有共享可变状态、且结果能按 index
// 回填的阶段（staff、measure）；保证输出顺序与串行路径一致。
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <thread>
#include <vector>

namespace aiaomr::cli {

// 线程数上限 8：格数通常 3–200，再多的 worker 只会和 OpenCV 内部线程抢核。
// AIAOMR_THREADS 可覆盖（=1 强制串行，便于 A/B 与复现）。
inline unsigned cell_thread_count(std::size_t cells) {
    unsigned threads = std::max(1u, std::thread::hardware_concurrency());
    if (const char* env = std::getenv("AIAOMR_THREADS")) {
        const int parsed = std::atoi(env);
        if (parsed > 0) {
            threads = static_cast<unsigned>(parsed);
        }
    }
    threads = std::min(threads, 8u);
    return static_cast<unsigned>(std::min<std::size_t>(threads, std::max<std::size_t>(1, cells)));
}

template <typename Body> void parallel_for_cells(std::size_t cells, Body&& body) {
    if (cells == 0) {
        return;
    }
    const unsigned threads = cell_thread_count(cells);
    if (threads <= 1) {
        for (std::size_t index = 0; index < cells; ++index) {
            body(index);
        }
        return;
    }
    std::atomic<std::size_t> next{0};
    const auto worker = [&]() {
        for (;;) {
            const std::size_t index = next.fetch_add(1, std::memory_order_relaxed);
            if (index >= cells) {
                return;
            }
            body(index);
        }
    };
    std::vector<std::thread> pool;
    pool.reserve(threads);
    for (unsigned worker_index = 0; worker_index < threads; ++worker_index) {
        pool.emplace_back(worker);
    }
    for (std::thread& thread : pool) {
        thread.join();
    }
}

} // namespace aiaomr::cli
