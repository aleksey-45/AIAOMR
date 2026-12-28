// P0-1：review 清理安全边界（--review-group 白名单 / --review-root 受控目录 / clean_review_unit）。
// 用临时 base 目录模拟仓库根：所有校验/清理都发生在 fixture 内，不触碰真实 assessment/ 或系统目录。
#include <filesystem>
#include <string>

#include "catch_amalgamated.hpp"

#include "io.hpp"
#include "core/options.hpp"
#include "temp_root.hpp"

namespace fs = std::filesystem;

using aiaomr::cli::test_support::make_temp_root;
using aiaomr::test_support::write_text;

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
        for (const char* song :
             {"..", ".", "a/b", "a\\b", "", "x:y",
              // Windows 会剥掉尾随点/空格：`...` 落到 group 目录本身。
              "...", "....", "a.", "a ",
              // 设备名不能作目录名；通配符与 <>|" 不是合法 Windows 文件名。
              "NUL", "con", "COM1", "nul.txt", "a*b", "a?b", "a|b", "a\"b", "a<b", "a>b"}) {
            std::string why;
            INFO(song);
            CHECK_FALSE(aiaomr::cli::clean_review_unit(review_root, "P", song, base, &why));
            CHECK_FALSE(why.empty());
        }
        CHECK(fs::exists(review_root / "P" / "song" / "old.json"));
        CHECK(fs::exists(review_root / "other" / "keep" / "keep.txt"));
        CHECK(fs::exists(base / "assessment" / "P" / "keep" / "keep.txt"));
    }

    SECTION("合法 song：内部点号不受影响，只删该单元") {
        REQUIRE(write_text(review_root / "P" / "song.v2" / "old.json", "old"));
        CHECK(aiaomr::cli::clean_review_unit(review_root, "P", "song.v2", base, &error));
        CHECK_FALSE(fs::exists(review_root / "P" / "song.v2"));
        CHECK(fs::exists(review_root / "P" / "song" / "old.json"));
        CHECK(fs::exists(review_root / "P" / "other_song" / "keep.txt"));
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
