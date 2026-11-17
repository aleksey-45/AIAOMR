#pragma once

// CLI 参数与入口：只用 public API，不读层内 DTO 字段。
#include <filesystem>
#include <optional>
#include <string>

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::cli {

struct RunOptions {
    std::filesystem::path input;
    std::filesystem::path out;
    std::filesystem::path dump_dir;
    std::filesystem::path review_root;
    std::filesystem::path config;
    std::string song;
    std::string class_arg{"auto"};
    std::string until{"purify"};
    std::string provider{"stub"};
    std::string review_group{"single"};
    int strings{0};
    bool dump{false};
    bool review{false};
    bool json{false};
    bool stitch_gaps{false};
};

std::optional<recognition::InputClass> parse_input_class(const std::string& text);

// 解析参数并执行；返回值即进程退出码。
int run_cli(int argc, char** argv);

}  // namespace aiaomr::cli
