#include "client_parts.hpp"

#include <cstdlib>

namespace aiaomr::recognition::internal {
namespace {

constexpr const char* kDefaultBaseUrl = "https://api.deepseek.com";
constexpr const char* kDefaultModel = "deepseek-chat";

}  // namespace

std::string environment_value(const char* name) {
    const char* value = std::getenv(name);
    return value == nullptr ? std::string() : std::string(value);
}

std::string resolve_api_key() { return environment_value("DEEPSEEK_API_KEY"); }

DeepSeekConfig resolve_deepseek_config(const RecognizeOptions& options) {
    DeepSeekConfig config;
    config.base_url = environment_value("AIAOMR_VLM_BASE_URL");
    if (config.base_url.empty()) {
        config.base_url = kDefaultBaseUrl;
    }
    config.model = options.model.empty() ? environment_value("AIAOMR_VLM_MODEL")
                                         : options.model;
    if (config.model.empty()) {
        config.model = kDefaultModel;
    }
    config.api_key = resolve_api_key();
    return config;
}

}  // namespace aiaomr::recognition::internal
