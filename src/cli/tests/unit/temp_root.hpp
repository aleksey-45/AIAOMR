#pragma once

// CLI unit 测试共用临时根目录：chrono 唯名 + 系统临时目录失败时回退 cwd。
// 只允许 src/cli/tests/unit/ 内 include；不承载生产逻辑。
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace aiaomr::cli::test_support {

namespace fs = std::filesystem;

// 每次用唯一目录名，并显式检查创建成功：固定名字的残留目录（不同 ACL 或并发 run）
// 会让 create_directories 静默失败，测试就退化成“空目录”，报错却看不出原因。
inline fs::path make_temp_root(const std::string& name, std::string* error) {
    std::error_code ec;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    // 某些受限环境里子进程不能写系统临时目录；先试系统临时目录，失败则退到当前工作目录
    // （ctest 的工作目录是构建目录，仍在仓库内，可写）。
    std::vector<fs::path> bases;
    if (const fs::path base = fs::temp_directory_path(ec); !ec) {
        bases.push_back(base);
    }
    bases.push_back(fs::current_path(ec));
    fs::path dir;
    std::string last_error;
    for (const fs::path& base : bases) {
        const fs::path candidate = base / (name + "_" + std::to_string(stamp));
        std::error_code create_error;
        fs::create_directories(candidate, create_error);
        if (!create_error) {
            dir = candidate;
            break;
        }
        last_error = "create_directories(" + candidate.string() + "): " + create_error.message();
    }
    if (dir.empty()) {
        *error = last_error;
        return {};
    }
    return dir;
}

} // namespace aiaomr::cli::test_support
