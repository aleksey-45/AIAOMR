#pragma once

// assemble/layout 内部 tick 数学单源：四分音符=960 tick，全音符=4*960=3840 tick。
// 写层 validate 与装配 rhythm 共用，避免两处取整/默认值漂移。

#include "aiaomr/assemble/api.hpp"

namespace aiaomr::assemble::detail {

// 沿用既有 tick 分辨率（四分音符 960 tick），不新增校准候选常量。
constexpr int kTicksPerQuarter = 960;

// DurationValue 合法值检查（防御非法枚举转换）。
inline bool valid_duration(DurationValue value) {
    switch (value) {
    case DurationValue::kWhole:
    case DurationValue::kHalf:
    case DurationValue::kQuarter:
    case DurationValue::kEighth:
    case DurationValue::kSixteenth:
    case DurationValue::kThirtySecond:
    case DurationValue::kSixtyFourth:
        return true;
    }
    return false;
}

// 时值 -> tick；附点加原值一半（保持既有整数运算顺序）。
inline int duration_ticks(DurationValue value, bool dotted) {
    const int base = (kTicksPerQuarter * 4) / static_cast<int>(value);
    return dotted ? base * 3 / 2 : base;
}

// 拍号 -> 小节 tick；无法用整数 tick 表达时返回 0，由调用方决定默认值或报错。
inline int measure_ticks(int beats, int beat_type) {
    if (beats <= 0 || beat_type <= 0 || (kTicksPerQuarter * 4) % beat_type != 0) {
        return 0;
    }
    return beats * ((kTicksPerQuarter * 4) / beat_type);
}

} // namespace aiaomr::assemble::detail
