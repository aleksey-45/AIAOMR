#pragma once

#include <cmath>

namespace aiaomr::common {

// dump 数值精度契约（见 docs/spec/measure_spec.md §4 数值精度）：
// 几何/分数/比率在序列化边界统一保留 4 位小数。
//
// 为什么需要：float 字段直接赋给 Json 会被提升成 0.100000001490116 这类尾巴，
// 且随编译器/FMA 变化，逐字节回归会飘。这里只改写出值，不改计算与内存中的精度；
// 非有限值（NaN/Inf）写成 0，避免 Json 里出现 null 或抛异常。
inline double json_number(double value) {
    if (!std::isfinite(value)) {
        return 0.0;
    }
    return static_cast<double>(std::llround(value * 10000.0)) / 10000.0;
}

} // namespace aiaomr::common
