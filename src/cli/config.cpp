#include "config.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;

common::Json load_merged_config(const fs::path& extra_config) {
    common::Json config = common::Json::object();
    for (const char* name : {"configs/recognition.toml", "configs/purify.toml",
                             "configs/skeleton.toml", "configs/measure.toml"}) {
        const fs::path path = name;
        if (fs::is_regular_file(path)) {
            if (auto loaded = common::load_config(path); loaded) {
                for (auto& [key, value] : loaded.value().items()) {
                    config[key] = value;
                }
            }
        }
    }
    if (!extra_config.empty()) {
        if (auto loaded = common::load_config(extra_config); loaded) {
            for (auto& [key, value] : loaded.value().items()) {
                config[key] = value;
            }
        }
    }
    return config;
}

}  // namespace aiaomr::cli
