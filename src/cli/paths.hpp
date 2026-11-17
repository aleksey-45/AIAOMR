#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace aiaomr::cli {

std::string timestamp_now();
bool natural_less(const std::string& left, const std::string& right);
std::vector<std::filesystem::path> collect_images(const std::filesystem::path& input);
std::string ascii_song_name(const std::string& raw);

}  // namespace aiaomr::cli
