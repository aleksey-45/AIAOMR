// P0-12：provider / stub-path 参数校验。
// 校验逻辑在 options.hpp 的 header-only helper 里，run_command 在 config 加载后、review 清理/
// 读图前调用；这里验证 helper 语义（拒绝 → fail_bad_arguments）。坏参数 → exit 3 的真实
// CLI 路径当前没有自动化测试，helper 语义是唯一覆盖。
#include <filesystem>
#include <string>

#include "catch_amalgamated.hpp"

#include "io.hpp"
#include "core/options.hpp"
#include "temp_root.hpp"

namespace fs = std::filesystem;

using aiaomr::cli::test_support::make_temp_root;
using aiaomr::test_support::write_text;

TEST_CASE("P0-12: provider/stub-path 校验（--class 不跳过；CLI 覆盖 config）") {
    std::string error;
    const fs::path base = make_temp_root("aiaomr_cli_provider", &error);
    INFO(error);
    REQUIRE_FALSE(base.empty());
    const fs::path stub_file = base / "default.json";
    const fs::path stub_dir = base / "stub_dir";
    REQUIRE(write_text(stub_file, R"({"class":"P"})"));
    REQUIRE(fs::create_directories(stub_dir));
    REQUIRE(write_text(stub_dir / "default.json", R"({"class":"V"})"));
    const auto resolve = [&base](const aiaomr::cli::RunOptions& run, const fs::path& config_stub) {
        return aiaomr::cli::resolve_provider_options(run, config_stub, base);
    };

    SECTION("stub 缺 stub path：即使 --class P 也是参数错误") {
        aiaomr::cli::RunOptions run;
        run.provider = "stub";
        run.class_arg = "auto";
        const auto missing = resolve(run, {});
        CHECK_FALSE(missing.ok);
        CHECK(missing.error.find("stub-path") != std::string::npos);
        // --class 有值时也不跳过 provider/stub_path 校验。
        run.class_arg = "P";
        CHECK_FALSE(resolve(run, {}).ok);
    }

    SECTION("stub 路径不存在：参数错误") {
        aiaomr::cli::RunOptions run;
        run.provider = "stub";
        run.class_arg = "P";
        run.stub_path = base / "missing.json";
        const auto missing = resolve(run, {});
        CHECK_FALSE(missing.ok);
        CHECK(missing.error.find("not found") != std::string::npos);
    }

    SECTION("合法文件/目录（相对路径按 base 解析）") {
        aiaomr::cli::RunOptions run;
        run.provider = "stub";
        run.stub_path = stub_file;
        auto resolved = resolve(run, {});
        REQUIRE(resolved.ok);
        CHECK(resolved.stub_path == fs::weakly_canonical(stub_file));
        run.stub_path = fs::path("stub_dir");
        resolved = resolve(run, {});
        REQUIRE(resolved.ok);
        CHECK(resolved.stub_path == fs::weakly_canonical(stub_dir));
    }

    SECTION("config stub_path 生效；CLI 非空时覆盖 config") {
        aiaomr::cli::RunOptions run;
        run.provider = "stub";
        auto from_config = resolve(run, stub_file);
        REQUIRE(from_config.ok);
        CHECK(from_config.stub_path == fs::weakly_canonical(stub_file));
        run.stub_path = stub_dir;
        // CLI 合法路径优先：config 指向不存在路径也不影响。
        auto from_cli = resolve(run, base / "missing_config_stub.json");
        REQUIRE(from_cli.ok);
        CHECK(from_cli.stub_path == fs::weakly_canonical(stub_dir));
    }

    SECTION("非法 provider：即使带 --class P 且 stub path 合法也被拒") {
        aiaomr::cli::RunOptions run;
        run.provider = "bogus";
        run.class_arg = "P";
        run.stub_path = stub_file;
        const auto invalid = resolve(run, {});
        CHECK_FALSE(invalid.ok);
        CHECK(invalid.error.find("--provider") != std::string::npos);
    }

    SECTION("deepseek 不需要 stub path；--class P 不因缺 stub path 失败") {
        aiaomr::cli::RunOptions run;
        run.provider = "deepseek";
        run.class_arg = "P";
        const auto resolved = resolve(run, {});
        CHECK(resolved.ok);
        CHECK(resolved.stub_path.empty());
    }

    std::error_code ignored;
    fs::remove_all(base, ignored);
}
