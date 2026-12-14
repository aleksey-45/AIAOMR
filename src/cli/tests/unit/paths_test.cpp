// --input 的顺序契约：多文件按给定顺序（V 的帧序），目录按文件名自然序。
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#include "core/events.hpp"
#include "core/options.hpp"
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

// --------------------------- P0-1：review 清理安全边界 ---------------------------
// 用临时 base 目录模拟仓库根：所有校验/清理都发生在 fixture 内，不触碰真实 assessment/ 或系统目录。
namespace {

fs::path make_temp_root(const std::string& name, std::string* error) {
    std::error_code ec;
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    std::vector<fs::path> bases;
    if (const fs::path base = fs::temp_directory_path(ec); !ec) {
        bases.push_back(base);
    }
    bases.push_back(fs::current_path(ec));
    for (const fs::path& base : bases) {
        const fs::path candidate = base / (name + "_" + std::to_string(stamp));
        std::error_code create_error;
        fs::create_directories(candidate, create_error);
        if (!create_error) {
            return candidate;
        }
        *error = "create_directories(" + candidate.string() + "): " + create_error.message();
    }
    return {};
}

bool write_text(const fs::path& path, const std::string& text) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream stream(path, std::ios::binary);
    stream << text;
    return static_cast<bool>(stream);
}

} // namespace

TEST_CASE("P0-1: --review-group 白名单只接受 single|P|V|S") {
    for (const char* valid : {"single", "P", "V", "S"}) {
        INFO(valid);
        CHECK(aiaomr::cli::is_valid_review_group(valid));
    }
    for (const char* invalid : {"", "p", "v", "s", "Single", "P/V", "P\\V"}) {
        INFO(invalid);
        CHECK_FALSE(aiaomr::cli::is_valid_review_group(invalid));
    }
    for (const char* invalid : {"..", "../P", "/P", "P ", "all", "."}) {
        INFO(invalid);
        CHECK_FALSE(aiaomr::cli::is_valid_review_group(invalid));
    }
}

TEST_CASE("P0-1: --review-root 只允许受控生成目录") {
    std::string error;
    const fs::path base = make_temp_root("aiaomr_cli_review_root", &error);
    INFO(error);
    REQUIRE_FALSE(base.empty());
    const fs::path default_root = fs::weakly_canonical(base / "assessment" / "review");
    const fs::path tmp_root = fs::weakly_canonical(base / "build" / "tmp" / "review_x");

    SECTION("合法：默认根、build/tmp 下相对/绝对路径、受控根子目录") {
        auto default_resolved = aiaomr::cli::resolve_review_root("assessment/review", base, &error);
        REQUIRE(default_resolved.has_value());
        CHECK(default_resolved->lexically_normal() == default_root);
        auto tmp_resolved = aiaomr::cli::resolve_review_root("build/tmp/review_x", base, &error);
        REQUIRE(tmp_resolved.has_value());
        CHECK(tmp_resolved->lexically_normal() == tmp_root);
        auto abs_resolved = aiaomr::cli::resolve_review_root(
            (base / "build" / "tmp" / "review_x").string(), base, &error);
        REQUIRE(abs_resolved.has_value());
        CHECK(abs_resolved->lexically_normal() == tmp_root);
        auto sub_resolved =
            aiaomr::cli::resolve_review_root("assessment/review/custom", base, &error);
        REQUIRE(sub_resolved.has_value());
        CHECK(sub_resolved->lexically_normal() == (default_root / "custom"));
    }

    SECTION("拒绝：仓库根/语料目录/任意目录/.. 穿越") {
        std::error_code temp_error;
        const fs::path system_dir = fs::temp_directory_path(temp_error);
        const auto rejects = [&](const std::string& raw) {
            INFO(raw);
            std::string why;
            CHECK_FALSE(aiaomr::cli::resolve_review_root(raw, base, &why).has_value());
            CHECK_FALSE(why.empty());
        };
        rejects(base.string());
        rejects("assessment");
        rejects("assessment/P");
        rejects("assessment/review/../P");
        rejects("assessment/review/..");
        rejects("build/tmp");
        rejects("build/tmp/../P");
        rejects("..");
        rejects("../review");
        rejects("other/dir");
        rejects("");
        if (!system_dir.empty()) {
            rejects(system_dir.string());
        }
    }

    std::error_code ignored;
    fs::remove_all(base, ignored);
}

TEST_CASE("P0-1: review 清理只删受控根下的单元，危险目标不删任何内容") {
    std::string error;
    const fs::path base = make_temp_root("aiaomr_cli_review_clean", &error);
    INFO(error);
    REQUIRE_FALSE(base.empty());
    const fs::path review_root = base / "assessment" / "review";
    const fs::path tmp_review_root = base / "build" / "tmp" / "review_x";
    // fixture：受控根下的目标单元 + 同根其它单元 + 同级语料目录（必须保持原样）。
    REQUIRE(write_text(review_root / "P" / "song" / "old.json", "old"));
    REQUIRE(write_text(review_root / "P" / "other_song" / "keep.txt", "keep"));
    REQUIRE(write_text(review_root / "other" / "keep" / "keep.txt", "keep"));
    REQUIRE(write_text(base / "assessment" / "P" / "keep" / "keep.txt", "corpus"));
    REQUIRE(write_text(tmp_review_root / "P" / "song" / "old.json", "old"));
    REQUIRE(write_text(tmp_review_root / "P" / "other_song" / "keep.txt", "keep"));

    SECTION("危险 group/root/song 全部拒绝且不删除任何文件") {
        for (const char* group : {"..", "../P", "P/../../..", "/abs", "", "p"}) {
            std::string why;
            INFO(group);
            CHECK_FALSE(aiaomr::cli::clean_review_unit(review_root, group, "song", base, &why));
            CHECK_FALSE(why.empty());
        }
        const auto rejects_root = [&](const std::string& root) {
            std::string why;
            INFO(root);
            CHECK_FALSE(aiaomr::cli::clean_review_unit(root, "P", "song", base, &why));
            CHECK_FALSE(why.empty());
        };
        rejects_root(base.string());
        rejects_root((base / "assessment").string());
        rejects_root((base / "assessment" / "P").string());
        for (const char* song : {"..", ".", "a/b", "a\\b", "", "x:y"}) {
            std::string why;
            INFO(song);
            CHECK_FALSE(aiaomr::cli::clean_review_unit(review_root, "P", song, base, &why));
            CHECK_FALSE(why.empty());
        }
        CHECK(fs::exists(review_root / "P" / "song" / "old.json"));
        CHECK(fs::exists(review_root / "other" / "keep" / "keep.txt"));
        CHECK(fs::exists(base / "assessment" / "P" / "keep" / "keep.txt"));
    }

    SECTION("合法目标：只删 <review_root>/<group>/<song>，同根/语料/其它单元保留") {
        CHECK(aiaomr::cli::clean_review_unit(review_root, "P", "song", base, &error));
        CHECK_FALSE(fs::exists(review_root / "P" / "song"));
        CHECK(fs::exists(review_root / "P" / "other_song" / "keep.txt"));
        CHECK(fs::exists(review_root / "other" / "keep" / "keep.txt"));
        CHECK(fs::exists(base / "assessment" / "P" / "keep" / "keep.txt"));

        CHECK(aiaomr::cli::clean_review_unit(tmp_review_root, "P", "song", base, &error));
        CHECK_FALSE(fs::exists(tmp_review_root / "P" / "song"));
        CHECK(fs::exists(tmp_review_root / "P" / "other_song" / "keep.txt"));
    }

    std::error_code ignored;
    fs::remove_all(base, ignored);
}

// --------------------------- P0-12：provider / stub-path 参数校验 ---------------------------
// 校验逻辑在 options.hpp 的 header-only helper 里，run_command 在 config 加载后、review 清理/
// 读图前调用；这里验证 helper 语义（拒绝 → fail_bad_arguments → exit 3 已有 P0-11 测试覆盖）。

TEST_CASE("P0-12: CLI 默认 provider 是 deepseek") {
    const aiaomr::cli::RunOptions defaults;
    CHECK(defaults.provider == "deepseek");
    CHECK(defaults.stub_path.empty());
}

TEST_CASE("P0-12: provider 白名单只接受 deepseek|stub") {
    CHECK(aiaomr::cli::is_valid_provider("deepseek"));
    CHECK(aiaomr::cli::is_valid_provider("stub"));
    for (const char* invalid : {"", "DeepSeek", "STUB", "bogus", "class-hint", "stub "}) {
        INFO(invalid);
        CHECK_FALSE(aiaomr::cli::is_valid_provider(invalid));
    }
}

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

TEST_CASE("P0-12: 校验失败经 fail_bad_arguments 返回 exit 3 并带 E_BAD_ARGUMENTS") {
    std::string error;
    const fs::path base = make_temp_root("aiaomr_cli_provider_exit", &error);
    INFO(error);
    REQUIRE_FALSE(base.empty());
    aiaomr::cli::RunOptions run;
    run.provider = "stub";
    run.class_arg = "P"; // 带 --class 也必须被拒
    const auto resolved = aiaomr::cli::resolve_provider_options(run, {}, base);
    REQUIRE_FALSE(resolved.ok);

    std::ostringstream captured_out;
    std::ostringstream captured_err;
    std::streambuf* previous_out = std::cout.rdbuf(captured_out.rdbuf());
    std::streambuf* previous_err = std::cerr.rdbuf(captured_err.rdbuf());
    const int code = aiaomr::cli::fail_bad_arguments(resolved.error, true);
    std::cout.rdbuf(previous_out);
    std::cerr.rdbuf(previous_err);
    CHECK(code == aiaomr::cli::kExitCodeBadArguments);
    CHECK(captured_out.str().find("run.failed") != std::string::npos);
    CHECK(captured_out.str().find("E_BAD_ARGUMENTS") != std::string::npos);
    CHECK(captured_err.str().find("E_BAD_ARGUMENTS") != std::string::npos);

    std::error_code ignored;
    fs::remove_all(base, ignored);
}
