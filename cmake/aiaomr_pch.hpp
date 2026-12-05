// 预编译头内容：所有层 public 头都会带上的固定大头。
//
// 只由 CMake 的 target_precompile_headers 使用，不参与业务 include；改这里等于改所有
// 启用 PCH 的 target 的编译前导，但不会改变源码的 include 结构或层依赖。
#pragma once

#include "aiaomr/common/api.hpp"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
