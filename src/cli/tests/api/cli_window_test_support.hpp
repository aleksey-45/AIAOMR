#pragma once

// CLI 页窗口/合成页测试共用辅助：合成 P 谱页、目录树比较、事件名提取、hanabi V 语料。
// 只在 src/cli/tests/api/ 的测试内 include；不承载生产逻辑。
#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "catch_amalgamated.hpp"
#include "image.hpp"
#include "io.hpp"

namespace aiaomr::cli::test_support {

namespace common = aiaomr::common;
namespace fs = std::filesystem;

using aiaomr::test_support::blank_rgb;
using aiaomr::test_support::paint_line;
using aiaomr::test_support::read_bytes;

// 与 purify 系统行单测同构的 P 合成页：400×500，staff 5 线（60..140，线距 20）、TAB 4 线
// （230..320，弦距 30 = 1.5×20）；P 归一化测到 deg=20，处于 [20,30] 内不缩放，
// --rows staff,tab 严格配对。
inline constexpr int kPageWidth = 400;
inline constexpr int kPageHeight = 500;
inline constexpr uint8_t kInk = 30;

inline common::Image make_score_page() {
    common::Image image = blank_rgb(kPageWidth, kPageHeight);
    for (int line = 0; line < 5; ++line) {
        paint_line(image, 60 + line * 20, kInk, 2);
    }
    for (int line = 0; line < 4; ++line) {
        paint_line(image, 230 + line * 30, kInk, 2);
    }
    return image;
}

inline fs::path repo_root() {
    return fs::path(AIAOMR_CONFIGS_DIR).parent_path();
}

// 目录下全部普通文件的相对路径（generic，升序）。
inline std::set<std::string> tree_files(const fs::path& root) {
    std::set<std::string> files;
    if (!fs::is_directory(root)) {
        return files;
    }
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (entry.is_regular_file()) {
            files.insert(fs::relative(entry.path(), root).generic_string());
        }
    }
    return files;
}

// 目录树逐字节一致；skip 谓词命中的相对路径两侧都忽略（purify report 的 duration_ms 属
// 计时噪声）。比较用字节而非哈希：与 measure_stage_test / window_streaming_test 的原有断言一致。
template <typename Skip>
void check_same_tree_by_pred(const fs::path& left, const fs::path& right, Skip skip) {
    std::set<std::string> left_files = tree_files(left);
    std::set<std::string> right_files = tree_files(right);
    std::erase_if(left_files, skip);
    std::erase_if(right_files, skip);
    CHECK(left_files == right_files);
    for (const std::string& file : left_files) {
        if (right_files.count(file) == 0) {
            continue;
        }
        INFO("file: " << file);
        CHECK(read_bytes(left / file) == read_bytes(right / file));
    }
}

inline void check_same_tree(const fs::path& left, const fs::path& right,
                            const std::set<std::string>& skip = {}) {
    check_same_tree_by_pred(left, right,
                            [&skip](const std::string& file) { return skip.count(file) != 0; });
}

inline std::vector<std::string> event_names(const std::vector<common::Json>& events) {
    std::vector<std::string> names;
    names.reserve(events.size());
    for (const common::Json& event : events) {
        names.push_back(event.value("event", ""));
    }
    return names;
}

// hanabi V 语料（真实 5 帧；只用这一个 V 单元做 CLI 快速回归）。V 语料不入库：
// 调用方先用 hanabi_available() 守卫并以 SKIP 显式跳过，不伪装通过。
inline bool hanabi_available() {
    const fs::path dir = repo_root() / "assessment" / "V" / "bass" / "hanabi";
    return fs::is_regular_file(dir / "manifest.json") && fs::is_directory(dir / "images");
}

inline std::vector<std::string> hanabi_images() {
    const fs::path dir = repo_root() / "assessment" / "V" / "bass" / "hanabi";
    const auto manifest = common::parse_json_file(dir / "manifest.json");
    REQUIRE(manifest.ok());
    std::vector<std::string> images;
    for (const common::Json& item : manifest.value().at("images")) {
        images.push_back((dir / item.get<std::string>()).string());
    }
    return images;
}

inline void skip_without_hanabi() {
    SKIP("assessment/V/bass/hanabi corpus is local-only and not available");
}

} // namespace aiaomr::cli::test_support
