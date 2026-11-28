#include "aiaomr/measure/api.hpp"

#include <filesystem>
#include <fstream>

#include "../internal.hpp"

// 中间导出：measure.json。单格 overlay/contact 已随旧 review 链路删除，
// 人工审核图统一由 CLI 的 page_XXX.<stage>.review.png 生成。

namespace aiaomr::measure {
namespace detail {

bool write_result_json(const MeasureResult& result, const std::filesystem::path& path) {
    if (!path.parent_path().empty()) {
        std::error_code ignored;
        std::filesystem::create_directories(path.parent_path(), ignored);
    }
    std::ofstream stream(path, std::ios::binary);
    if (!stream) {
        return false;
    }
    stream << common::write_json_string(to_json(result)) << "\n";
    return static_cast<bool>(stream);
}

}  // namespace detail

void dump(const MeasureResult& result, const common::DumpOptions& options) {
    if (!options.json) {
        return;
    }
    std::error_code ignored;
    std::filesystem::create_directories(options.dir, ignored);
    (void)detail::write_result_json(result, options.dir / "measure.json");
}

}  // namespace aiaomr::measure
