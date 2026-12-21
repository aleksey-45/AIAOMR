#pragma once

// assemble/layout 内部 tick 数学单源：GP5 quarterTime=960，全音符=4*960=3840 tick。
// 写层 validate 与装配 rhythm 共用，避免两处取整/默认值漂移。

#include "aiaomr/assemble/api.hpp"

namespace aiaomr::assemble::detail {

// GP5 的 Duration.quarterTime；沿用既有格式不变量名，不新增校准候选常量。
constexpr int kTicksPerQuarter = 960;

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
