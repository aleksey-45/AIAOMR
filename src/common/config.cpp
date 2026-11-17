#include "aiaomr/common/api.hpp"

#include <toml++/toml.hpp>

namespace aiaomr::common {
namespace {

Json toml_to_json(const toml::node& node) {
    if (node.is_table()) {
        Json object = Json::object();
        const auto& table = *node.as_table();
        for (const auto& [key, value] : table) {
            object[std::string(key.str())] = toml_to_json(value);
        }
        return object;
    }
    if (node.is_array()) {
        Json array = Json::array();
        for (const auto& value : *node.as_array()) {
            array.push_back(toml_to_json(value));
        }
        return array;
    }
    if (node.is_string()) {
        return node.value<std::string>().value_or("");
    }
    if (node.is_integer()) {
        return node.value<int64_t>().value_or(0);
    }
    if (node.is_floating_point()) {
        return node.value<double>().value_or(0.0);
    }
    if (node.is_boolean()) {
        return node.value<bool>().value_or(false);
    }
    return Json();
}

}  // namespace

Result<Json> load_config(const std::filesystem::path& path) {
    if (!std::filesystem::is_regular_file(path)) {
        return make_error(ErrorCode::kConfigError, "config not found: " + path.string());
    }
    try {
        toml::table table = toml::parse_file(path.string());
        return toml_to_json(table);
    } catch (const toml::parse_error& exc) {
        return make_error(ErrorCode::kConfigError,
                          "invalid config " + path.string() + ": " +
                              std::string(exc.description()));
    }
}

}  // namespace aiaomr::common
