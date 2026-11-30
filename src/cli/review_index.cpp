#include "review_index.hpp"

#include <iostream>

#include "aiaomr/common/api.hpp"
#include "io.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::Json;

void update_review_index(const fs::path& root, const RunOptions& run, const std::string& entry_id,
                         const std::vector<std::string>& stages) {
    const fs::path index_path = root / "index.json";
    Json index;
    if (fs::is_regular_file(index_path)) {
        if (auto parsed = common::parse_json_file(index_path); parsed) {
            index = parsed.value();
        }
    }
    if (!index.is_object()) {
        index = Json::object();
    }
    index["schema_version"] = 1;
    index["run"] = root.filename().string();
    index["timezone"] = "Asia/Shanghai";
    index["mode"] = run.review_group == "single" ? "single" : "assessment";
    if (!index.contains("units") || !index["units"].is_array()) {
        index["units"] = Json::array();
    }
    Json* target = nullptr;
    for (auto& unit : index["units"]) {
        if (unit.value("class", "") == run.review_group && unit.value("id", "") == entry_id) {
            target = &unit;
            break;
        }
    }
    if (target == nullptr) {
        Json created;
        created["class"] = run.review_group;
        created["id"] = entry_id;
        created["stages"] = Json::array();
        index["units"].push_back(created);
        target = &index["units"].back();
    }
    for (const auto& stage : stages) {
        bool present = false;
        for (const auto& existing : (*target)["stages"]) {
            if (existing == stage) {
                present = true;
                break;
            }
        }
        if (!present) {
            (*target)["stages"].push_back(stage);
        }
    }
    if (auto written = write_text_file(index_path, common::write_json_string(index) + "\n");
        !written) {
        std::cerr << "aiaomr: review index: " << written.error().message << "\n";
    }
}

}  // namespace aiaomr::cli
