// --input 的顺序契约：多文件按给定顺序（V 的帧序），目录按文件名自然序。
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "core/paths.hpp"

namespace fs = std::filesystem;

namespace {

// 每次用唯一目录名，并显式检查创建/写入成功：固定名字的残留目录（不同 ACL 或并发 run）
// 会让 create_directories 静默失败，测试就退化成“空目录”，报错却看不出原因。
fs::path make_temp_dir(const std::string& name, std::string* error) {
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
    for (const std::string& file : {"b.png", "a.png", "c.png"}) {
        std::ofstream stream(dir / file, std::ios::binary);
        stream << "not-a-real-png";
        if (!stream) {
            *error = "ofstream failed: " + (dir / file).string();
            return {};
        }
    }
    return dir;
}

std::vector<std::string> names(const std::vector<fs::path>& paths) {
    std::vector<std::string> out;
    out.reserve(paths.size());
    for (const fs::path& path : paths) {
        out.push_back(path.filename().string());
    }
    return out;
}

} // namespace

TEST_CASE("collect_images: 多文件保持给定顺序") {
    std::string error;
    const fs::path dir = make_temp_dir("aiaomr_cli_paths_order", &error);
    INFO(error);
    REQUIRE_FALSE(dir.empty());
    REQUIRE(fs::exists(dir / "a.png"));
    const std::vector<std::string> inputs{(dir / "c.png").string(), (dir / "a.png").string(),
                                          (dir / "b.png").string()};
    CHECK(names(aiaomr::cli::collect_images(inputs)) ==
          std::vector<std::string>{"c.png", "a.png", "b.png"});
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("collect_images: 目录按文件名自然序") {
    std::string error;
    const fs::path dir = make_temp_dir("aiaomr_cli_paths_natural", &error);
    INFO(error);
    REQUIRE_FALSE(dir.empty());
    REQUIRE(fs::exists(dir / "a.png"));
    CHECK(names(aiaomr::cli::collect_images({dir.string()})) ==
          std::vector<std::string>{"a.png", "b.png", "c.png"});
    std::error_code ignored;
    fs::remove_all(dir, ignored);
}

TEST_CASE("review 根目录固定 assessment/review，不再按 run 建时间戳目录") {
    const fs::path root = aiaomr::cli::default_review_root();
    CHECK(root.filename() == "review");
    CHECK(root.parent_path().filename() == "assessment");
    CHECK(aiaomr::cli::sanitize_run_name("da shi/x") == "da_shi_x");
    CHECK(aiaomr::cli::sanitize_run_name(" .. ") == "run");
}

TEST_CASE("natural_less: 超长数字串按数值排序且不抛异常") {
    CHECK(aiaomr::cli::natural_less("page_2.png", "page_10.png"));
    CHECK(aiaomr::cli::natural_less("page_0009.png", "page_10.png"));
    CHECK(aiaomr::cli::natural_less("page_000123456789012345678901.png",
                                    "page_123456789012345678902.png"));
    CHECK_FALSE(aiaomr::cli::natural_less("page_123456789012345678902.png",
                                          "page_000123456789012345678901.png"));
}

TEST_CASE("collect_images: 不存在的输入返回空") {
    CHECK(aiaomr::cli::collect_images({(fs::temp_directory_path() / "no_such_dir_x").string()})
              .empty());
    CHECK(aiaomr::cli::collect_images({}).empty());
}
