#include "dump.hpp"

#include <cstdio>
#include <fstream>
#include <string>

#include "aiaomr/common/api.hpp"
#include "../log.hpp"

namespace aiaomr::recognition::internal {
namespace {

// recognition 没有坐标可画，review 只输出 profile JSON，不生成标注图片。
std::string format_page_number(int page) {
    char buffer[16] = {};
    std::snprintf(buffer, sizeof(buffer), "%03d", page + 1);
    return buffer;
}

}  // namespace

void write_profile_review(const ImageProfile& profile, int page,
                          const common::DumpOptions& options) {
    if (options.dir.empty() || !options.json) {
        return;
    }
    std::error_code create_error;
    std::filesystem::create_directories(options.dir, create_error);
    if (create_error) {
        log_warning("profile dump dir create failed: " + create_error.message());
        return;
    }
    const std::filesystem::path path =
        options.dir / ("page_" + format_page_number(page) + ".profile.json");
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        log_warning("profile dump write failed: " + path.string());
        return;
    }
    out << to_json(profile).dump(2) << "\n";
}

}  // namespace aiaomr::recognition::internal
