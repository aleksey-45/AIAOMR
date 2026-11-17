#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "options.hpp"

namespace aiaomr::cli {

void update_review_index(const std::filesystem::path& root, const RunOptions& run,
                         const std::string& entry_id,
                         const std::vector<std::string>& stages);

}  // namespace aiaomr::cli
