#pragma once

// assemble/layout 内部：ScoreDocument 模型校验实现入口（公开类型/声明见 assemble/api.hpp）。
// 只校验模型不变量；目标格式可表示范围（头部字段/反复次数等）由 writers 层各自校验。
// 只在 assemble/layout 内部使用。

#include "aiaomr/assemble/api.hpp"
