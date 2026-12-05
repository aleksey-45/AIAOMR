#include "catch_amalgamated.hpp"

#include <filesystem>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/purify/api.hpp"
#include "aiaomr/recognition/api.hpp"
#include "aiaomr/skeleton/api.hpp"

#include "core/config.hpp"

// 单一真相守卫：configs/*.toml 的显式值与代码 struct 默认值必须一致。
// 否则“不带 --config 的默认行为”和“仓库配置的默认行为”会悄悄分成两套。
// 改默认值时必须同时改 toml（这是期望的约束，不是测试噪声）。

namespace {

namespace fs = std::filesystem;

aiaomr::common::Json load_config_file(const char* name) {
    const fs::path path = fs::path(AIAOMR_CONFIGS_DIR) / name;
    auto loaded = aiaomr::common::load_config(path);
    REQUIRE(loaded.ok());
    return loaded.take();
}

const aiaomr::common::Json& empty_config() {
    static const aiaomr::common::Json empty = aiaomr::common::Json::object();
    return empty;
}

// 把 [skeleton.<module>] 嵌套子段展平成旧扁平 [skeleton] 键，验证 load_options 的兼容 fallback
// 覆盖配置文件里的每一个键（键名不变，所以展平后应解析出同一份默认值）。
aiaomr::common::Json flatten_skeleton_config(aiaomr::common::Json config) {
    aiaomr::common::Json flat = aiaomr::common::Json::object();
    for (auto& [key, value] : config["skeleton"].items()) {
        if (value.is_object()) {
            for (auto& [inner_key, inner_value] : value.items()) {
                flat[inner_key] = inner_value;
            }
        } else {
            flat[key] = value;
        }
    }
    aiaomr::common::Json result = aiaomr::common::Json::object();
    result["skeleton"] = flat;
    return result;
}

}  // namespace

TEST_CASE("config: toml 解析结果等于代码默认值") {
    SECTION("recognition.toml") {
        auto from_toml = aiaomr::recognition::load_options(load_config_file("recognition.toml"));
        auto defaults = aiaomr::recognition::load_options(empty_config());
        REQUIRE(from_toml.ok());
        REQUIRE(defaults.ok());
        CHECK(from_toml.value() == defaults.value());
    }
    SECTION("purify.toml") {
        auto from_toml = aiaomr::purify::load_options(load_config_file("purify.toml"));
        auto defaults = aiaomr::purify::load_options(empty_config());
        REQUIRE(from_toml.ok());
        REQUIRE(defaults.ok());
        CHECK(from_toml.value() == defaults.value());
    }
    SECTION("skeleton.toml") {
        auto from_toml = aiaomr::skeleton::load_options(load_config_file("skeleton.toml"));
        auto defaults = aiaomr::skeleton::load_options(empty_config());
        REQUIRE(from_toml.ok());
        REQUIRE(defaults.ok());
        CHECK(from_toml.value() == defaults.value());
    }
    SECTION("skeleton.toml 展平回旧扁平键") {
        // 旧扁平 [skeleton] 配置必须仍解析出同一份默认值：嵌套段与扁平 fallback 两条路径
        // 覆盖同一组键，且键名/默认值不变。
        auto flattened = flatten_skeleton_config(load_config_file("skeleton.toml"));
        auto from_flat = aiaomr::skeleton::load_options(flattened);
        auto defaults = aiaomr::skeleton::load_options(empty_config());
        REQUIRE(from_flat.ok());
        REQUIRE(defaults.ok());
        CHECK(from_flat.value() == defaults.value());
    }
    SECTION("measure.toml") {
        auto from_toml = aiaomr::measure::load_options(load_config_file("measure.toml"));
        auto defaults = aiaomr::measure::load_options(empty_config());
        REQUIRE(from_toml.ok());
        REQUIRE(defaults.ok());
        CHECK(from_toml.value() == defaults.value());
    }
    SECTION("measure.toml [measure.rests]") {
        auto from_toml = aiaomr::measure::load_rest_options(load_config_file("measure.toml"));
        auto defaults = aiaomr::measure::load_rest_options(empty_config());
        REQUIRE(from_toml.ok());
        REQUIRE(defaults.ok());
        CHECK(from_toml.value() == defaults.value());
    }
}

TEST_CASE("config: 未知键/错误结构返回 E_CONFIG_ERROR") {
    SECTION("仓库 configs 全部通过校验") {
        for (const char* name :
             {"recognition.toml", "purify.toml", "skeleton.toml", "measure.toml"}) {
            INFO(name);
            CHECK(aiaomr::cli::validate_config(load_config_file(name)).ok());
        }
    }
    SECTION("measure.rests.types 是合法子段") {
        const auto config = aiaomr::common::Json::parse(
            R"({"measure":{"rests":{"types":{"whole":{"fill_min":0.5}}}}})");
        CHECK(aiaomr::cli::validate_config(config).ok());
    }
    SECTION("未知嵌套键") {
        const auto config =
            aiaomr::common::Json::parse(R"({"skeleton":{"lines":{"typo_spacing":1.0}}})");
        auto valid = aiaomr::cli::validate_config(config);
        REQUIRE_FALSE(valid.ok());
        CHECK(valid.error().code == aiaomr::common::ErrorCode::kConfigError);
        CHECK(valid.error().message.find("skeleton.lines.typo_spacing") != std::string::npos);
    }
    SECTION("未知顶层段") {
        const auto config = aiaomr::common::Json::parse(R"({"writer":{"tempo":120}})");
        auto valid = aiaomr::cli::validate_config(config);
        REQUIRE_FALSE(valid.ok());
        CHECK(valid.error().code == aiaomr::common::ErrorCode::kConfigError);
    }
    SECTION("子段写成标量") {
        const auto config = aiaomr::common::Json::parse(R"({"skeleton":{"lines":3}})");
        auto valid = aiaomr::cli::validate_config(config);
        REQUIRE_FALSE(valid.ok());
        CHECK(valid.error().code == aiaomr::common::ErrorCode::kConfigError);
    }
}
