#pragma once

// writers/gp7 内部：纯 C++ ZIP store（无压缩）容器写出，供 .gp 打包 VERSION/Content 条目。
// 条目顺序即写入顺序；文件名按 UTF-8 标记（GPIF 条目名均为 ASCII）。

#include <string>
#include <utility>
#include <vector>

namespace aiaomr::writers::detail {

// 生成完整 ZIP 字节：每条目 local file header + data，随后 central directory + EOCD。
// 不支持 ZIP64/压缩/加密；GP7 容器只有几个小条目。
std::string build_zip(const std::vector<std::pair<std::string, std::string>>& entries);

} // namespace aiaomr::writers::detail
