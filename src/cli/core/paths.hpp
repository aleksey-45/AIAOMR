#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace aiaomr::cli {

std::string sanitize_run_name(const std::string& name);
// review 根目录固定 assessment/review：单元按 <group>/<song> 平铺，每次 run 覆盖上一次，
// 不再按时间戳建子目录。--review-root 可覆盖。
std::filesystem::path default_review_root();
bool natural_less(const std::string& left, const std::string& right);
// 解析 --input：
//   - 单个目录：按文件名自然序收集（page_2 < page_10）；
//   - 多个文件：严格保持给定顺序（V 的“自上而下”捕获顺序就是内容顺序，不能重排）；
//   - 单个文件：就那一张。找不到图像时返回空。
std::vector<std::filesystem::path> collect_images(const std::vector<std::string>& inputs);
std::string ascii_song_name(const std::string& raw);

} // namespace aiaomr::cli
