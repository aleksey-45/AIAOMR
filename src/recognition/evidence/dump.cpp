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

common::Result<void> write_profile_review(const ImageProfile& profile, int page,
                                          const common::DumpOptions& options) {
    if (options.dir.empty() || !options.json) {
        return {};
    }
    const std::filesystem::path path =
        options.dir / ("page_" + format_page_number(page) + ".profile.json");
    return common::write_json_file(path, to_json(profile));
}

}  // namespace aiaomr::recognition::internal
