#include "write_stage.hpp"

#include <utility>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::cli {
using common::Result;

Result<WriteStageOutput> write_score(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const assemble::WriterMetadata& metadata,
                                     const std::filesystem::path& output_path, bool strict,
                                     const std::vector<measure::StaffSymbols>& staff_symbols) {
    // 装配/lossy 合并/strict 拒绝都在 writers::write_score；CLI 只做选项映射与结果拆包。
    writers::WriteOptions options;
    options.strict = strict;
    auto written =
        writers::write_score(skeleton, measures, metadata, output_path, options, staff_symbols);
    if (!written) {
        return written.error();
    }
    writers::ScoreWriteResult result = written.take();
    WriteStageOutput output;
    output.layout = std::move(result.layout);
    output.write = std::move(result.write);
    return output;
}

} // namespace aiaomr::cli
