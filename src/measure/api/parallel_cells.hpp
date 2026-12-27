#pragma once

// measure 层内部：按显示格并行的小工具（A2 把 CLI 私有并行编排下沉到层内）。
// 只用于格与格之间没有共享可变状态、且结果能按 index 回填的阶段（staff、measure）；
// 保证输出顺序与串行路径一致。AIAOMR_THREADS=1 可退回串行做 A/B 与复现。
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

namespace aiaomr::measure::detail {

// 线程数上限 8：格数通常 3–200，再多的 worker 只会和 OpenCV 内部线程抢核。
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
    pool.reserve(threads - 1);
    for (unsigned worker_index = 1; worker_index < threads; ++worker_index) {
        pool.emplace_back(worker);
    }
    // 调用线程自己也参与取格：比"另起 threads 个 worker 后干等"少建一个线程，也避免主线程空转。
    worker();
    for (std::thread& thread : pool) {
        thread.join();
    }
}

} // namespace aiaomr::measure::detail
