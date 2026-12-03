#pragma once

#include <filesystem>
#include <string>

#include "aiaomr/common/api.hpp"

namespace aiaomr::cli {

common::Result<void> write_text_file(const std::filesystem::path& path, const std::string& text);

}  // namespace aiaomr::cli
