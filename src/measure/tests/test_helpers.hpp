#pragma once

// measure 测试公共小工具：临时目录 / 文件字节 / 仓库根定位。
// 临时产物只落 build/team/measure（ctest 的 cwd 在构建目录内），不写系统 temp。

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace aiaomr::measure::test {
namespace fs = std::filesystem;

// 清空并重建 cwd/measure_test_tmp/<name>；ctest 下 cwd 在 build/team/measure 内。
inline fs::path make_temp_dir(const std::string& name) {
    std::error_code ignored;
    const fs::path base = fs::current_path() / "measure_test_tmp";
    fs::create_directories(base, ignored);
    const fs::path dir = base / name;
    fs::remove_all(dir, ignored);
    fs::create_directories(dir, ignored);
    return dir;
}

inline std::vector<uint8_t> read_file_bytes(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(stream),
                                std::istreambuf_iterator<char>());
}

inline bool file_exists(const fs::path& dir, const std::string& name) {
    return fs::is_regular_file(dir / name);
}

// 从本文件位置向上找仓库根（含 configs/ 与 assessment/）；找不到则回退 cwd 向上。
inline fs::path repo_root() {
    fs::path path(__FILE__);
    for (int i = 0; i < 6; ++i) {
        path = path.parent_path();
    }
    if (fs::is_directory(path / "configs")) {
        return path;
    }
    fs::path cwd = fs::current_path();
    for (int i = 0; i < 8; ++i) {
        if (fs::is_directory(cwd / "configs")) {
            return cwd;
        }
        if (!cwd.has_parent_path()) {
            break;
        }
        cwd = cwd.parent_path();
    }
    return path;
}

}  // namespace aiaomr::measure::test
