#pragma once

// CLI 内部：按显示格并行的小工具。只用于格与格之间没有共享可变状态、且结果能按 index
// 回填的阶段（staff、measure）；保证输出顺序与串行路径一致。
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <system_error>
#include <thread>
#include <vector>

namespace aiaomr::cli {

// 线程数上限 8：格数通常 3–200，再多的 worker 只会和 OpenCV 内部线程抢核。
// 线程数上限默认 min(8, 逻辑核)：实测 12/16 线程在这个负载上不再变快（OpenCV 内部线程
// 与内存带宽成为瓶颈），反而在 V 单元上更慢。AIAOMR_THREADS 可覆盖（=1 强制串行，
// 便于 A/B 与复现；上限仍是逻辑核数）。
inline unsigned cell_thread_count(std::size_t cells) {
    const unsigned hardware = std::max(1u, std::thread::hardware_concurrency());
    unsigned threads = std::min(hardware, 8u);
    if (const char* env = std::getenv("AIAOMR_THREADS")) {
        const char* end = env + std::strlen(env);
        int parsed = 0;
        const auto result = std::from_chars(env, end, parsed);
        if (result.ec == std::errc{} && result.ptr == end && parsed > 0) {
            threads = std::min(static_cast<unsigned>(parsed), hardware);
        } else {
            std::cerr << "aiaomr: warning: invalid AIAOMR_THREADS=\"" << env
                      << "\" (expected positive integer); using " << threads << " threads\n";
        }
    }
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
