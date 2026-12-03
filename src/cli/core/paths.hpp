#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace aiaomr::cli {

std::string timestamp_now();
bool natural_less(const std::string& left, const std::string& right);
// 解析 --input：
//   - 单个目录：按文件名自然序收集（page_2 < page_10）；
//   - 多个文件：严格保持给定顺序（V 的“自上而下”捕获顺序就是内容顺序，不能重排）；
//   - 单个文件：就那一张。找不到图像时返回空。
std::vector<std::filesystem::path> collect_images(const std::vector<std::string>& inputs);
std::string ascii_song_name(const std::string& raw);

}  // namespace aiaomr::cli
