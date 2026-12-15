// A6 配置单源：层 loader 是唯一键清单/校验器；CLI validate_config 与之一致；configs 每个键
// 都被校验。（--help / cwd 等 CLI 入口测试见 config_cli_test.cpp。）
#include "catch_amalgamated.hpp"

#include <filesystem>
#include <string>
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

fs::path repo_configs() {
    return fs::path(AIAOMR_CONFIGS_DIR);
}

void collect_leaf_paths(const common::Json& node, const std::string& prefix,
                        std::vector<std::string>& paths) {
    if (!node.is_object()) {
        paths.push_back(prefix);
        return;
    }
    for (const auto& [key, value] : node.items()) {
        collect_leaf_paths(value, prefix.empty() ? key : prefix + "." + key, paths);
    }
}

const common::Json& value_at_path(const common::Json& root, const std::string& path) {
    const common::Json* node = &root;
    std::size_t begin = 0;
    while (true) {
        const std::size_t dot = path.find('.', begin);
        const std::string key =
            path.substr(begin, dot == std::string::npos ? std::string::npos : dot - begin);
        node = &node->at(key);
        if (dot == std::string::npos) {
            return *node;
        }
        begin = dot + 1;
    }
}

void replace_at_path(common::Json& root, const std::string& path, const common::Json& value) {
    common::Json* node = &root;
    std::size_t begin = 0;
    while (true) {
        const std::size_t dot = path.find('.', begin);
        const std::string key =
            path.substr(begin, dot == std::string::npos ? std::string::npos : dot - begin);
        if (dot == std::string::npos) {
            (*node)[key] = value;
            return;
        }
        node = &(*node)[key];
        begin = dot + 1;
    }
}

common::Json wrong_type_value(const common::Json& value) {
    if (value.is_boolean()) {
        return "not-a-bool";
    }
    if (value.is_number_integer()) {
        return "not-an-int";
    }
    if (value.is_number_float()) {
        return "not-a-number";
    }
    if (value.is_string()) {
        return 42;
    }
    return "not-a-value";
}

} // namespace

TEST_CASE("A6 config: CLI validate_config 与各层 loader 错误语义一致") {
    const common::Json bad_purify =
        common::Json::parse(R"({"purify": {"clean": {"content_margin": "wide"}}})");
    const auto cli_purify = cli::validate_config(bad_purify);
    const auto layer_purify = aiaomr::purify::load_options(bad_purify);
    REQUIRE_FALSE(cli_purify.ok());
    REQUIRE_FALSE(layer_purify.ok());
    CHECK(cli_purify.error().code == common::ErrorCode::kConfigError);
    CHECK(cli_purify.error().message == layer_purify.error().message);

    const common::Json bad_skeleton = common::Json::parse(R"({"skeleton": {"max_pages": "many"}})");
    const auto cli_skeleton = cli::validate_config(bad_skeleton);
    const auto layer_skeleton = aiaomr::skeleton::load_options(bad_skeleton);
    REQUIRE_FALSE(cli_skeleton.ok());
    REQUIRE_FALSE(layer_skeleton.ok());
    CHECK(cli_skeleton.error().message == layer_skeleton.error().message);

    const common::Json bad_recognition =
        common::Json::parse(R"({"recognition": {"max_side_px": "wide"}})");
    const auto cli_recognition = cli::validate_config(bad_recognition);
    const auto layer_recognition = aiaomr::recognition::load_options(bad_recognition);
    REQUIRE_FALSE(cli_recognition.ok());
    REQUIRE_FALSE(layer_recognition.ok());
    CHECK(cli_recognition.error().message == layer_recognition.error().message);

    const common::Json bad_rests =
        common::Json::parse(R"({"measure": {"rests": {"band_pad_deg": "bad"}}})");
    const auto cli_rests = cli::validate_config(bad_rests);
    const auto layer_rests = aiaomr::measure::load_rest_options(bad_rests);
    REQUIRE_FALSE(cli_rests.ok());
    REQUIRE_FALSE(layer_rests.ok());
    CHECK(cli_rests.error().message == layer_rests.error().message);

    const common::Json bad_measure = common::Json::parse(R"({"measure": {"top_pad_deg": 0.5}})");
    const auto cli_measure = cli::validate_config(bad_measure);
    const auto layer_measure = aiaomr::measure::load_options(bad_measure);
    REQUIRE_FALSE(cli_measure.ok());
    REQUIRE_FALSE(layer_measure.ok());
    CHECK(cli_measure.error().message == layer_measure.error().message);
}

TEST_CASE("A6 config: 合法键（含旧扁平键/rests.types）被 CLI 与层共同接受") {
    SECTION("旧扁平 purify 键") {
        const common::Json config = common::Json::parse(R"({"purify": {"min_deskew_deg": 0.8}})");
        CHECK(cli::validate_config(config).ok());
        CHECK(aiaomr::purify::load_options(config).ok());
    }
    SECTION("旧扁平 skeleton 键（整份 configs/skeleton.toml 展平）") {
        auto loaded = common::load_config(repo_configs() / "skeleton.toml");
        REQUIRE(loaded.ok());
        common::Json flat = common::Json::object();
        for (const auto& [key, value] : loaded.value()["skeleton"].items()) {
            if (value.is_object()) {
                for (const auto& [inner_key, inner_value] : value.items()) {
                    flat[inner_key] = inner_value;
                }
            } else {
                flat[key] = value;
            }
        }
        const common::Json config = {{"skeleton", flat}};
        CHECK(cli::validate_config(config).ok());
        const auto options = aiaomr::skeleton::load_options(config);
        REQUIRE(options.ok());
        CHECK(options.value() == aiaomr::skeleton::SkeletonOptions{});
    }
    SECTION("measure.rests.types.<kind>") {
        const common::Json config = common::Json::parse(
            R"({"measure": {"rests": {"types": {"whole": {"fill_min": 0.5}}}}})");
        CHECK(cli::validate_config(config).ok());
        CHECK(aiaomr::measure::load_rest_options(config).ok());
    }
}

TEST_CASE("A6 config: 仓库 configs 每个标量键都被层校验器覆盖（坏类型必报错）") {
    auto merged = cli::load_merged_config_from(repo_configs(), {});
    REQUIRE(merged.ok());
    std::vector<std::string> paths;
    collect_leaf_paths(merged.value(), "", paths);
    // 与 tools/check_config_defaults.py 的 checked=53 同口径（recognition 7 + purify 13 +
    // skeleton 24 + measure.rests 9）。
    CHECK(paths.size() == 53);
    for (const std::string& path : paths) {
        INFO("mutated key: " << path);
        common::Json mutated = merged.value();
        replace_at_path(mutated, path, wrong_type_value(value_at_path(merged.value(), path)));
        const auto valid = cli::validate_config(mutated);
        REQUIRE_FALSE(valid.ok());
        CHECK(valid.error().code == common::ErrorCode::kConfigError);
        CHECK(valid.error().message.find(path) != std::string::npos);
    }
}

TEST_CASE("A6 config: 顶层段/根类型校验") {
    SECTION("根不是 table") {
        const common::Json config = common::Json::array();
        const auto valid = cli::validate_config(config);
        REQUIRE_FALSE(valid.ok());
        CHECK(valid.error().code == common::ErrorCode::kConfigError);
        CHECK(valid.error().message.find("config root") != std::string::npos);
    }
    SECTION("未知顶层段") {
        const common::Json config = common::Json::parse(R"({"writer": {"tempo": 120}})");
        const auto valid = cli::validate_config(config);
        REQUIRE_FALSE(valid.ok());
        CHECK(valid.error().code == common::ErrorCode::kConfigError);
        CHECK(valid.error().message.find("unknown config section: writer") != std::string::npos);
    }
    SECTION("顶层段不是 table") {
        const common::Json config = common::Json::parse(R"({"purify": 3})");
        const auto valid = cli::validate_config(config);
        REQUIRE_FALSE(valid.ok());
        CHECK(valid.error().code == common::ErrorCode::kConfigError);
        CHECK(valid.error().message.find("config purify") != std::string::npos);
    }
}
