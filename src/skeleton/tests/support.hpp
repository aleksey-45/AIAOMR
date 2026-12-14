#pragma once

// skeleton 测试共用灰度页/画线助手；只允许 src/skeleton/tests/ 内 include。
#include <cstddef>
#include <cstdint>
#include <filesystem>

#include "../internal/image.hpp"

namespace aiaomr::skeleton::test_support {

inline detail::Gray blank_page(int width, int height, uint8_t paper) {
    detail::Gray gray;
    gray.width = width;
    gray.height = height;
    gray.pixels.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), paper);
    return gray;
}

inline void plot(detail::Gray& gray, int x, int y, uint8_t ink) {
    if (x < 0 || y < 0 || x >= gray.width || y >= gray.height) {
        return;
    }
    gray.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(gray.width) +
                static_cast<std::size_t>(x)] = ink;
}

inline void plot_row(detail::Gray& gray, int y, int thickness, uint8_t ink) {
    for (int row = y; row < y + thickness && row < gray.height; ++row) {
        for (int x = 0; x < gray.width; ++x) {
            plot(gray, x, row, ink);
        }
    }
}

inline void plot_hline(detail::Gray& gray, int y, int thickness, uint8_t ink) {
    plot_row(gray, y, thickness, ink);
}

// 从本文件位置（或 ctest 的 cwd）向上找含 configs/ 与 assessment/ 的仓库根；
// 用于读取 assessment 原图做真实页 fixture 测试（不生成新图）。
inline std::filesystem::path repo_root() {
    namespace fs = std::filesystem;
    const auto has_root = [](const fs::path& dir) {
        return fs::is_directory(dir / "configs") && fs::is_directory(dir / "assessment");
    };
    fs::path path(__FILE__);
    for (int i = 0; i < 8; ++i) {
        path = path.parent_path();
        if (path.empty()) {
            break;
        }
        if (has_root(path)) {
            return path;
        }
    }
    fs::path cwd = fs::current_path();
    for (int i = 0; i < 8; ++i) {
        if (has_root(cwd)) {
            return cwd;
        }
        if (!cwd.has_parent_path()) {
            break;
        }
        cwd = cwd.parent_path();
    }
    return {};
}

}  // namespace aiaomr::skeleton::test_support
