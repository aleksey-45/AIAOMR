// --input 的顺序契约：多文件按给定顺序（V 的帧序），目录按文件名自然序。
#include <filesystem>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "io.hpp"
#include "core/paths.hpp"
#include "temp_root.hpp"

namespace fs = std::filesystem;

using aiaomr::cli::test_support::make_temp_root;
using aiaomr::test_support::write_text;

namespace {

fs::path make_temp_dir(const std::string& name, std::string* error) {
    const fs::path dir = make_temp_root(name, error);
    if (dir.empty()) {
        return {};
    }
    for (const std::string& file : {"b.png", "a.png", "c.png"}) {
        if (!write_text(dir / file, "not-a-real-png")) {
            *error = "write failed: " + (dir / file).string();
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

TEST_CASE("natural_less: 超长数字串按数值排序且不抛异常") {
    CHECK(aiaomr::cli::natural_less("page_2.png", "page_10.png"));
    CHECK(aiaomr::cli::natural_less("page_0009.png", "page_10.png"));
    CHECK(aiaomr::cli::natural_less("page_000123456789012345678901.png",
                                    "page_123456789012345678902.png"));
    CHECK_FALSE(aiaomr::cli::natural_less("page_123456789012345678902.png",
                                          "page_000123456789012345678901.png"));
}
