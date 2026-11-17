#include "io.hpp"

#include <fstream>

namespace aiaomr::cli {

common::Result<void> write_text_file(const std::filesystem::path& path, const std::string& text) {
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return common::make_error(common::ErrorCode::kToolError,
                                  "cannot write: " + path.string());
    }
    out << text;
    return common::Result<void>{};
}

}  // namespace aiaomr::cli
