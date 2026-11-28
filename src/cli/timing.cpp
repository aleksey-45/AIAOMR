#include "timing.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace aiaomr::cli {
namespace {

// 保留 3 位小数：微秒级抖动保留信息，又不会让 JSON 过长。
double round_ms(double ms) { return std::round(ms * 1000.0) / 1000.0; }

// nearest-rank：第 ceil(p*n) 个样本（1 起），越界夹到边界。
double percentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) {
        return 0.0;
    }
    const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(sorted.size())));
    const std::size_t index = rank == 0 ? 0 : std::min(rank - 1, sorted.size() - 1);
    return sorted[index];
}

}  // namespace

SampleStats summarize(const std::vector<double>& samples) {
    SampleStats stats;
    if (samples.empty()) {
        return stats;
    }
    std::vector<double> sorted = samples;
    std::sort(sorted.begin(), sorted.end());
    double sum = 0.0;
    for (const double value : sorted) {
        sum += value;
    }
    stats.count = static_cast<int>(sorted.size());
    stats.mean = round_ms(sum / static_cast<double>(sorted.size()));
    stats.p50 = round_ms(percentile(sorted, 0.50));
    stats.p95 = round_ms(percentile(sorted, 0.95));
    stats.max = round_ms(sorted.back());
    return stats;
}

common::Json to_json(const SampleStats& stats) {
    return common::Json{{"count", stats.count},
                        {"mean", stats.mean},
                        {"p50", stats.p50},
                        {"p95", stats.p95},
                        {"max", stats.max}};
}

void StageTimings::add(std::string_view stage, double ms) {
    for (auto& [name, value] : entries_) {
        if (name == stage) {
            value += ms;
            return;
        }
    }
    entries_.emplace_back(std::string(stage), ms);
}

double StageTimings::get(std::string_view stage) const {
    for (const auto& [name, value] : entries_) {
        if (name == stage) {
            return value;
        }
    }
    return 0.0;
}

void StageTimings::set_total_ms(double ms) { total_ms_ = ms; }

double StageTimings::total_ms() const { return total_ms_; }

common::Json StageTimings::to_json() const {
    common::Json stages = common::Json::object();
    for (const auto& [name, value] : entries_) {
        stages[name] = round_ms(value);
    }
    stages["total"] = round_ms(total_ms_);
    return stages;
}

std::string StageTimings::to_line() const {
    std::ostringstream line;
    line.setf(std::ios::fixed);
    line.precision(1);
    line << "total=" << total_ms_ << "ms";
    for (const auto& [name, value] : entries_) {
        line << " " << name << "=" << value << "ms";
    }
    return line.str();
}

double elapsed_ms(std::chrono::steady_clock::time_point start) {
    const auto delta = std::chrono::steady_clock::now() - start;
    return std::chrono::duration<double, std::milli>(delta).count();
}

ScopedTimer::ScopedTimer(StageTimings& timings, std::string_view stage)
    : timings_(timings), stage_(stage), start_(std::chrono::steady_clock::now()) {}

ScopedTimer::~ScopedTimer() {
    // 析构时不抛异常：计时失败最多丢掉一条样本，不能影响流水线结果。
    if (!stopped_) {
        stop();
    }
}

double ScopedTimer::stop() {
    if (stopped_) {
        return 0.0;
    }
    stopped_ = true;
    const double ms = elapsed_ms(start_);
    timings_.add(stage_, ms);
    return ms;
}

}  // namespace aiaomr::cli
