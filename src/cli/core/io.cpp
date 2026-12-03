#include "io.hpp"

namespace aiaomr::cli {

common::Result<void> write_text_file(const std::filesystem::path& path, const std::string& text) {
    return common::write_text_file(path, text);
}

}  // namespace aiaomr::cli
