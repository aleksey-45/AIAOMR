// A6 配置单源：--config 深合并、多文件顺序、缺/坏 TOML 与未知键/坏类型的明确报错。
#include "catch_amalgamated.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "core/config.hpp"

namespace {

namespace fs = std::filesystem;
namespace common = aiaomr::common;
namespace cli = aiaomr::cli;

class TempDir {
  public:
    TempDir() {
        std::error_code ignored;
        // 系统临时目录在 Windows 上可能不可写；生成物统一放仓库 build/tmp（.gitignore）。
        path_ = fs::path(AIAOMR_CONFIGS_DIR).parent_path() / "build" / "tmp" / "a6_config_test";
        fs::remove_all(path_, ignored);
        fs::create_directories(path_, ignored);
    }
    ~TempDir() {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const fs::path& path() const {
        return path_;
    }

  private:
    fs::path path_;
};

fs::path write_config(const fs::path& dir, const std::string& name, const std::string& text) {
    const fs::path path = dir / name;
    std::ofstream file(path, std::ios::binary);
    file << text;
    file.close();
    return path;
}

fs::path repo_configs() {
    return fs::path(AIAOMR_CONFIGS_DIR);
}

void copy_repo_defaults(const fs::path& dir) {
    for (const char* name : {"recognition.toml", "purify.toml", "skeleton.toml", "measure.toml"}) {
        fs::copy_file(repo_configs() / name, dir / name, fs::copy_options::overwrite_existing);
    }
}

} // namespace

TEST_CASE("A6 config: 默认 4 份 TOML 合并结果不变") {
    auto merged = cli::load_merged_config_from(repo_configs(), {});
    REQUIRE(merged.ok());
    for (const char* name : {"recognition.toml", "purify.toml", "skeleton.toml", "measure.toml"}) {
        auto loaded = common::load_config(repo_configs() / name);
        REQUIRE(loaded.ok());
        const std::string section(name);
        const std::string key = section.substr(0, section.size() - 5);
        CHECK(merged.value()[key] == loaded.value()[key]);
    }
    CHECK(cli::validate_config(merged.value()).ok());
    CHECK(merged.value()["recognition"]["max_side_px"].get<int>() == 1600);
    CHECK(merged.value()["purify"]["clean"]["content_margin"].get<double>() == Catch::Approx(0.01));
    CHECK(merged.value()["skeleton"]["lines"]["line_spacing_tol"].get<double>() ==
          Catch::Approx(0.25));
    CHECK(merged.value()["measure"]["rests"]["tab_pad_deg"].get<double>() == Catch::Approx(0.55));
}

TEST_CASE("A6 config: 多个 --config 递归深合并，后给的覆盖先给的") {
    TempDir temp;
    const fs::path first = write_config(
        temp.path(), "first.toml",
        "[purify.clean]\ncontent_margin = 0.02\n[skeleton.lines]\nline_spacing_tol = 0.10\n");
    const fs::path second =
        write_config(temp.path(), "second.toml",
                     "[purify.clean]\ncontent_margin = 0.03\nmax_ui_cover = 0.50\n"
                     "[skeleton.lines]\ntab_spacing_ratio = 1.30\n");

    auto merged = cli::load_merged_config_from(repo_configs(), {first, second});
    REQUIRE(merged.ok());
    const common::Json& config = merged.value();
    // 同一子段里，先给的键与后给的键都在：table 递归合并，不是整段替换。
    CHECK(config["purify"]["clean"]["content_margin"].get<double>() == Catch::Approx(0.03));
    CHECK(config["purify"]["clean"]["max_ui_cover"].get<double>() == Catch::Approx(0.5));
    CHECK(config["purify"]["clean"]["min_overlap"].get<double>() == Catch::Approx(0.05));
    CHECK(config["purify"]["clean"]["enable_denoise"].get<bool>());
    CHECK(config["skeleton"]["lines"]["line_spacing_tol"].get<double>() == Catch::Approx(0.10));
    CHECK(config["skeleton"]["lines"]["tab_spacing_ratio"].get<double>() == Catch::Approx(1.30));
    // 未提到的默认配置全部保留。
    CHECK(config["skeleton"]["max_pages"].get<int>() == 64);
    CHECK(config["skeleton"]["split"]["staff_bar_coverage"].get<double>() == Catch::Approx(0.90));
    CHECK(config["recognition"]["max_pixels"].get<int>() == 1200000);
    CHECK(config["measure"]["rests"]["band_pad_deg"].get<double>() == Catch::Approx(0.5));

    const auto purify = aiaomr::purify::load_options(config);
    REQUIRE(purify.ok());
    CHECK(purify.value().content_margin == Catch::Approx(0.03));
    CHECK(purify.value().max_ui_cover == Catch::Approx(0.5));
    CHECK(purify.value().min_overlap == Catch::Approx(0.05));
    CHECK(purify.value().enable_denoise);
    CHECK(purify.value().max_deskew_deg == Catch::Approx(5.0));
    const auto skeleton = aiaomr::skeleton::load_options(config);
    REQUIRE(skeleton.ok());
    CHECK(skeleton.value().thresholds.lines.line_spacing_tol == Catch::Approx(0.10));
    CHECK(skeleton.value().thresholds.lines.tab_spacing_ratio == Catch::Approx(1.30));
    CHECK(skeleton.value().thresholds.split.staff_bar_coverage == Catch::Approx(0.90));
    CHECK(skeleton.value().max_pages == 64);

    // 顺序反过来：同键由 first 胜出，second 独有的 max_ui_cover 仍保留。
    auto reversed = cli::load_merged_config_from(repo_configs(), {second, first});
    REQUIRE(reversed.ok());
    CHECK(reversed.value()["purify"]["clean"]["content_margin"].get<double>() ==
          Catch::Approx(0.02));
    CHECK(reversed.value()["purify"]["clean"]["max_ui_cover"].get<double>() == Catch::Approx(0.5));
}

TEST_CASE("A6 config: 合法 --config 只覆盖给定键，其余保持仓库默认") {
    TempDir temp;
    const fs::path extra = write_config(temp.path(), "extra.toml",
                                        "[recognition]\nmax_side_px = 800\n"
                                        "[purify.scale]\nmax_staff_spacing_px = 32.0\n"
                                        "[skeleton.split]\nstaff_bar_coverage = 0.80\n"
                                        "[measure.rests]\nband_pad_deg = 0.70\n");
    auto merged = cli::load_merged_config_from(repo_configs(), {extra});
    REQUIRE(merged.ok());
    const common::Json& config = merged.value();

    const auto recognition = aiaomr::recognition::load_options(config);
    REQUIRE(recognition.ok());
    CHECK(recognition.value().max_side_px == 800);
    CHECK(recognition.value().max_pixels == 1200000);
    CHECK(recognition.value().jpeg_quality == 88);
    const auto purify = aiaomr::purify::load_options(config);
    REQUIRE(purify.ok());
    CHECK(purify.value().max_staff_spacing_px == Catch::Approx(32.0));
    CHECK(purify.value().min_staff_spacing_px == Catch::Approx(20.0));
    CHECK(purify.value().enable_deskew);
    const auto skeleton = aiaomr::skeleton::load_options(config);
    REQUIRE(skeleton.ok());
    CHECK(skeleton.value().thresholds.split.staff_bar_coverage == Catch::Approx(0.80));
    CHECK(skeleton.value().thresholds.split.tab_bar_coverage == Catch::Approx(0.75));
    const auto rests = aiaomr::measure::load_rest_options(config);
    REQUIRE(rests.ok());
    CHECK(rests.value().thresholds.global.band_pad_deg == Catch::Approx(0.70));
    CHECK(rests.value().thresholds.global.tab_pad_deg == Catch::Approx(0.55));
}

TEST_CASE("A6 config: 默认 TOML 缺文件/坏 TOML 报 E_CONFIG_ERROR") {
    TempDir temp;
    SECTION("默认目录空：缺 recognition.toml") {
        auto merged = cli::load_merged_config_from(temp.path(), {});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find("recognition.toml") != std::string::npos);
        CHECK(merged.error().message.find("required default config") != std::string::npos);
        CHECK(merged.error().message.find("repository root") != std::string::npos);
    }
    SECTION("缺 measure.toml") {
        for (const char* name : {"recognition.toml", "purify.toml", "skeleton.toml"}) {
            fs::copy_file(repo_configs() / name, temp.path() / name);
        }
        auto merged = cli::load_merged_config_from(temp.path(), {});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find("measure.toml") != std::string::npos);
        CHECK(merged.error().message.find("required default config") != std::string::npos);
    }
    SECTION("坏 TOML（默认配置）") {
        copy_repo_defaults(temp.path());
        write_config(temp.path(), "skeleton.toml", "[skeleton\nbroken = ");
        auto merged = cli::load_merged_config_from(temp.path(), {});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find("skeleton.toml") != std::string::npos);
        CHECK(merged.error().message.find("invalid config") != std::string::npos);
    }
}

TEST_CASE("A6 config: 显式 --config 缺文件/坏 TOML/未知键/坏类型均报 E_CONFIG_ERROR") {
    TempDir temp;
    SECTION("缺文件") {
        const fs::path missing = temp.path() / "missing.toml";
        auto merged = cli::load_merged_config_from(repo_configs(), {missing});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find(missing.string()) != std::string::npos);
    }
    SECTION("坏 TOML") {
        const fs::path bad = write_config(temp.path(), "bad.toml", "[purify\nbroken = ");
        auto merged = cli::load_merged_config_from(repo_configs(), {bad});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find(bad.filename().string()) != std::string::npos);
        CHECK(merged.error().message.find("invalid config") != std::string::npos);
    }
    SECTION("未知层键") {
        const fs::path extra =
            write_config(temp.path(), "unknown.toml", "[purify.clean]\ncontent_margn = 0.02\n");
        auto merged = cli::load_merged_config_from(repo_configs(), {extra});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find("unknown config key: purify.clean.content_margn") !=
              std::string::npos);
    }
    SECTION("坏类型") {
        const fs::path extra =
            write_config(temp.path(), "wrong.toml", "[purify.clean]\ncontent_margin = \"wide\"\n");
        auto merged = cli::load_merged_config_from(repo_configs(), {extra});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find("purify.clean.content_margin") != std::string::npos);
        CHECK(merged.error().message.find("expected number") != std::string::npos);
    }
    SECTION("未知顶层段") {
        const fs::path extra = write_config(temp.path(), "writer.toml", "[writer]\ntempo = 120\n");
        auto merged = cli::load_merged_config_from(repo_configs(), {extra});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find("unknown config section: writer") != std::string::npos);
    }
    SECTION("标量覆盖子段") {
        const fs::path extra = write_config(temp.path(), "scalar.toml", "[skeleton]\nlines = 3\n");
        auto merged = cli::load_merged_config_from(repo_configs(), {extra});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find("config skeleton.lines") != std::string::npos);
    }
    SECTION("第一份合法、第二份坏：整体报错") {
        const fs::path good =
            write_config(temp.path(), "good.toml", "[purify.clean]\ncontent_margin = 0.02\n");
        const fs::path bad = write_config(temp.path(), "bad_type.toml",
                                          "[skeleton.lines]\ntab_spacing_ratio = \"wide\"\n");
        auto merged = cli::load_merged_config_from(repo_configs(), {good, bad});
        REQUIRE_FALSE(merged.ok());
        CHECK(merged.error().code == common::ErrorCode::kConfigError);
        CHECK(merged.error().message.find("skeleton.lines.tab_spacing_ratio") != std::string::npos);
    }
}
