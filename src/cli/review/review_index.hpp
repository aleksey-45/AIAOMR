#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "../core/options.hpp"
#include "review_page.hpp"

namespace aiaomr::cli {

// review 阶段的对外名只在这里定义一次：页面文件名 page_XXX.<name>.review.png、
// annotations.<name>.review.json 与 index.json 的 stages 都从同一张表取，
// 避免多处手写字符串漂移。表内字符串属于对外产物，改动会改 review 产物路径/内容。
struct ReviewStageInfo {
    // 页面/annotations 文件名与 index.json 的 stages 字段用的阶段名
    const char* name;
    // annotations.json 的 layer 字段
    const char* layer;
};
ReviewStageInfo review_stage_info(ReviewStage stage);

const char* review_stage_name(ReviewStage stage);
const char* review_stage_layer(ReviewStage stage);

// index.json 的 stages 列表：recognition 恒在，其后按流水线顺序追加到 stage 为止。
std::vector<std::string> review_stages_through(ReviewStage stage);

void update_review_index(const std::filesystem::path& root, const RunOptions& run,
                         const std::string& entry_id,
                         const std::vector<std::string>& stages);

}  // namespace aiaomr::cli
