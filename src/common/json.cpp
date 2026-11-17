#include "aiaomr/common/api.hpp"

#include <fstream>
#include <sstream>

namespace aiaomr::common {

Result<Json> parse_json_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return make_error(ErrorCode::kInputError, "cannot open json: " + path.string());
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    try {
        return Json::parse(buffer.str());
    } catch (const Json::exception& exc) {
        return make_error(ErrorCode::kInputError,
                          "invalid json " + path.string() + ": " + exc.what());
    }
}

std::string write_json_string(const Json& json, bool pretty) {
    return json.dump(pretty ? 2 : -1);
}

}  // namespace aiaomr::common
