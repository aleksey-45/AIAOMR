#pragma once

// 跨层测试共享文件系统工具：scratch 目录（RAII 清理）、cwd 守卫、字节/文本读写。
// 仅依赖标准库；相对目录按 cwd 解析（ctest 工作目录），不写系统临时目录。
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace aiaomr::test_support {

namespace fs = std::filesystem;

// 清空并重建 dir（相对路径按 cwd 解析）；替代各测试里重复的 remove_all+create_directories。
inline fs::path scratch_dir(const fs::path& dir) {
    const fs::path target = dir.is_absolute() ? dir : fs::current_path() / dir;
    std::error_code ignored;
    fs::remove_all(target, ignored);
    fs::create_directories(target, ignored);
    return target;
}

// 测试结束自动清理的 scratch 目录；`dir / "file"` 与传参可直接当 fs::path 用。
class ScratchDir {
  public:
    explicit ScratchDir(const fs::path& dir) : path_(scratch_dir(dir)) {}
    ~ScratchDir() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    ScratchDir(const ScratchDir&) = delete;
    ScratchDir& operator=(const ScratchDir&) = delete;

    const fs::path& path() const {
        return path_;
    }
    fs::path operator/(const fs::path& leaf) const {
        return path_ / leaf;
    }
    operator const fs::path&() const {
        return path_;
    }

  private:
    fs::path path_;
};

inline std::vector<std::uint8_t> read_bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(file),
                                     std::istreambuf_iterator<char>());
}

inline std::string read_text(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

// 写文本（自动建父目录）；返回是否写成功。需要返回路径的调用方可自行 `dir / name`。
inline bool write_text(const fs::path& path, std::string_view text) {
    if (!path.parent_path().empty()) {
        std::error_code ignored;
        fs::create_directories(path.parent_path(), ignored);
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(file);
}

// 临时切 cwd（CLI 从 cwd 的 configs/ 读默认 TOML）；析构恢复。
class CwdGuard {
  public:
    explicit CwdGuard(const fs::path& next) : old_(fs::current_path()) {
        std::error_code ignored;
        fs::current_path(next, ignored);
    }
    ~CwdGuard() {
        std::error_code ignored;
        fs::current_path(old_, ignored);
    }
    CwdGuard(const CwdGuard&) = delete;
    CwdGuard& operator=(const CwdGuard&) = delete;

  private:
    fs::path old_;
};

} // namespace aiaomr::test_support
