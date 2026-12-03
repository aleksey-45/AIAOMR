#pragma once

// CLI 侧的性能观测：只统计墙钟耗时，不参与任何业务判断。
// 各阶段通过 ScopedTimer 记录到 StageTimings，结果写进 run.finished 事件的 timings_ms。
#include <chrono>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"

namespace aiaomr::cli {

// 单次采样的统计量（毫秒）。p50/p95 用 nearest-rank，样本少时按实际边界取。
struct SampleStats {
    int count{0};
    double mean{0.0};
    double p50{0.0};
    double p95{0.0};
    double max{0.0};
};

SampleStats summarize(const std::vector<double>& samples);

common::Json to_json(const SampleStats& stats);

// 阶段耗时累加器：同名阶段重复记录会相加，输出按插入顺序（即流水线顺序）。
class StageTimings {
public:
    void add(std::string_view stage, double ms);
    double get(std::string_view stage) const;
    void set_total_ms(double ms);
    double total_ms() const;

    // 阶段名 -> 累计毫秒；total 单独放在 "total" 键，不参与各阶段求和。
    common::Json to_json() const;
    // 便于人读的单行摘要，如 "total=1200.0ms purify=900.0ms skeleton=200.0ms"。
    std::string to_line() const;

    const std::vector<std::pair<std::string, double>>& entries() const { return entries_; }

private:
    std::vector<std::pair<std::string, double>> entries_;
    double total_ms_{0.0};
};

double elapsed_ms(std::chrono::steady_clock::time_point start);

// 作用域计时器：析构时把[start, 析构)的墙钟累加进 StageTimings。
// stop() 可提前结算，重复调用只生效一次。
class ScopedTimer {
public:
    ScopedTimer(StageTimings& timings, std::string_view stage);
    ~ScopedTimer();
    ScopedTimer(const ScopedTimer&) = delete;
    ScopedTimer& operator=(const ScopedTimer&) = delete;

    double stop();

private:
    StageTimings& timings_;
    std::string stage_;
    std::chrono::steady_clock::time_point start_;
    bool stopped_{false};
};

}  // namespace aiaomr::cli
