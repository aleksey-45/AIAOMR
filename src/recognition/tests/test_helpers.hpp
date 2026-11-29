#pragma once

// recognition 测试公共工具：fixture 路径、确定性测试图、临时目录、环境变量守卫。
// 所有测试离线；不读真实 key、不发网络。

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/recognition/api.hpp"

namespace aiaomr::test {

using common::Image;
using common::Json;

inline std::filesystem::path fixtures_dir() {
    return std::filesystem::path(AIAOMR_TEST_FIXTURES_DIR);
}

inline std::filesystem::path prompts_dir() {
    return fixtures_dir().parent_path().parent_path() / "prompts";
}

// 每个测试独立的临时目录（ctest 工作目录下），测试结束可删。
inline std::filesystem::path temp_dir(std::string_view name) {
    const auto dir = std::filesystem::current_path() / "test_tmp" / std::string(name);
    std::error_code error;
    std::filesystem::remove_all(dir, error);
    std::filesystem::create_directories(dir, error);
    return dir;
}

// 确定性伪随机测试图已删除：测试需要图片时必须使用真实图或其加工版本。

inline bool write_text_file(const std::filesystem::path& path, std::string_view text) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << text;
    return static_cast<bool>(out);
}

inline std::string read_text_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// RAII 环境变量守卫：测试内注入/清空 env，结束后恢复原值。
class ScopedEnvironmentVariable {
public:
    ScopedEnvironmentVariable(std::string name, std::string value)
        : name_(std::move(name)) {
        const char* previous = std::getenv(name_.c_str());
        if (previous != nullptr) {
            had_previous_ = true;
            previous_ = previous;
        }
        assign(value);
    }

    ~ScopedEnvironmentVariable() {
        if (had_previous_) {
            assign(previous_);
        } else {
            clear();
        }
    }

    ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
    ScopedEnvironmentVariable& operator=(const ScopedEnvironmentVariable&) = delete;

private:
    void assign(const std::string& value) {
#if defined(_WIN32)
        _putenv_s(name_.c_str(), value.c_str());
#else
        setenv(name_.c_str(), value.c_str(), 1);
#endif
    }

    void clear() {
#if defined(_WIN32)
        _putenv_s(name_.c_str(), "");
#else
        unsetenv(name_.c_str());
#endif
    }

    std::string name_;
    std::string previous_;
    bool had_previous_{false};
};

}  // namespace aiaomr::test
