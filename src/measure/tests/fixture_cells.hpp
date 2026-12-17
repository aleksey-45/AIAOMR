#pragma once

// measure 真实裁片 fixture 读取（skeleton.json → MeasureInput）：audit_test / multi_row_keep
// 共用。只读现有 dump（build/tmp/staff_fixtures 或 CLI dump root），不合成页面样本；
// 环境变量是否存在由调用方检查（缺省 SKIP）。
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"

namespace aiaomr::measure::test {

namespace fs = std::filesystem;

struct FixtureCells {
    std::vector<skeleton::MeasureInput> crops;
    std::map<int, std::size_t> by_index; // display index -> crops 下标
    int strings{0};
};

inline bool env_set(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr && *value != '\0';
}

// root 可为 CLI dump root（其下有 dump/skeleton）或直接指向 dump 目录。
inline bool load_fixture(const fs::path& root, FixtureCells& fixture) {
    fs::path dump = root / "dump";
    if (!fs::is_directory(dump)) {
        dump = root;
    }
    const auto json = common::parse_json_file(dump / "skeleton" / "skeleton.json");
    if (!json) {
        return false;
    }
    const common::Json& data = json.value();
    fixture.strings = data.contains("string_count") ? data.at("string_count").get<int>() : 0;
    std::map<int, const common::Json*> systems;
    for (const auto& system : data.at("systems")) {
        systems[system.at("index").get<int>()] = &system;
    }
    for (const auto& item : data.at("measures")) {
        skeleton::MeasureInput crop;
        crop.index = item.at("index").get<int>();
        crop.deg = item.at("deg").get<float>();
        crop.multi_rest_count = item.at("multi_rest_count").get<int>();
        const auto box = item.at("box");
        crop.box = common::Rect{box[0].get<int>(), box[1].get<int>(),
                                box[2].get<int>() - box[0].get<int>(),
                                box[3].get<int>() - box[1].get<int>()};
        // 审计/多行测试都在完整 crop.image 上跑：行线统一换成 crop.image 坐标，不设子图 offset。
        const auto system_it = systems.find(item.at("system").get<int>());
        if (system_it != systems.end()) {
            for (const auto& row : system_it->second->at("rows")) {
                const std::string kind = row.at("kind").get<std::string>();
                if (kind != "staff" && kind != "tab") {
                    continue;
                }
                std::vector<float>& lines = kind == "staff" ? crop.staff_lines : crop.tab_lines;
                if (!lines.empty()) {
                    continue;
                }
                for (const auto& line : row.at("lines")) {
                    lines.push_back(line.get<float>() - static_cast<float>(crop.box.y));
                }
            }
        }
        const auto image = common::decode_image(
            dump / "skeleton" / ("measure_" + std::to_string(crop.index) + ".crop.png"));
        if (!image) {
            continue;
        }
        crop.image = image.value();
        fixture.by_index[crop.index] = fixture.crops.size();
        fixture.crops.push_back(std::move(crop));
    }
    return !fixture.crops.empty();
}

} // namespace aiaomr::measure::test
