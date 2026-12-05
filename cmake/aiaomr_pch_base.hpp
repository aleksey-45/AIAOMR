// 不含 OpenCV 的预编译头：给不直接依赖 OpenCV 的 target（common/writers/cli）。
// 只由 CMake 使用，不参与业务 include。
#pragma once

#include "aiaomr/common/api.hpp"
