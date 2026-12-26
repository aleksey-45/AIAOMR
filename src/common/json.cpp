#include "aiaomr/common/api.hpp"

#include <cstddef>
#include <fstream>
#include <string>

namespace aiaomr::common {

Result<Json> parse_json_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        return make_error(ErrorCode::kInputError, "cannot open json: " + path.string());
    }
    const std::streamoff size = in.tellg();
    if (size < 0) {
        return make_error(ErrorCode::kInputError, "cannot size json: " + path.string());
    }
    std::string buffer(static_cast<std::size_t>(size), '\0');
    in.seekg(0);
    in.read(buffer.data(), size);
    if (!in && !in.eof()) {
        return make_error(ErrorCode::kInputError, "cannot read json: " + path.string());
    }
    try {
        return Json::parse(buffer.begin(), buffer.end());
    } catch (const Json::exception& exc) {
        return make_error(ErrorCode::kInputError,
                          "invalid json " + path.string() + ": " + exc.what());
    }
}

std::string write_json_string(const Json& json, bool pretty) {
    return json.dump(pretty ? 2 : -1);
}

Result<void> write_text_file(const std::filesystem::path& path, std::string_view text) {
    if (path.empty()) {
        return make_error(ErrorCode::kToolError, "cannot write empty path");
    }
    if (!path.parent_path().empty()) {
        std::error_code ignored;
        std::filesystem::create_directories(path.parent_path(), ignored);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return make_error(ErrorCode::kToolError, "cannot open for write: " + path.string());
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.flush();
    if (!out) {
        return make_error(ErrorCode::kToolError, "cannot write: " + path.string());
    }
    return {};
}

Result<void> write_json_file(const std::filesystem::path& path, const Json& json, bool pretty) {
    return write_text_file(path, write_json_string(json, pretty) + "\n");
}

}  // namespace aiaomr::common
