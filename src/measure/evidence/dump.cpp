#include "aiaomr/measure/api.hpp"

#include "../internal.hpp"

// 中间导出：measure.json。单格 overlay/contact 已随旧 review 链路删除，
// 人工审核图统一由 CLI 的 page_XXX.<stage>.review.png 生成。

namespace aiaomr::measure {
namespace detail {

common::Result<void> write_result_json(const MeasureResult& result,
                                       const std::filesystem::path& path) {
    return common::write_json_file(path, to_json(result));
}

}  // namespace detail

common::Result<void> dump(const MeasureResult& result, const common::DumpOptions& options) {
    if (!options.json) {
        return {};
    }
    return detail::write_result_json(result, options.dir / "measure.json");
}

}  // namespace aiaomr::measure
