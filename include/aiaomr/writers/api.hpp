#pragma once

// writers 层公共 API（M4 实现）：ScoreDocument 写出 .gp5（PyGuitarPro sidecar）。
// 当前只有契约与未实现桩，供 CLI 编译与后续里程碑接线。

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"

namespace aiaomr::writers {

using common::Result;

struct ScoreDocument {
    common::Json score{common::Json::object()};
};

struct WriteResult {
    bool roundtrip_ok{false};
    std::string output_path;
};

Result<WriteResult> write_gp5(const ScoreDocument& document,
                              const std::filesystem::path& output_path);

}  // namespace aiaomr::writers
