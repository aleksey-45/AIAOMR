#pragma once

// CLI 的 write 阶段（产品路径）：assemble_layout -> native GP5 编码，不读图。
// 只允许 src/cli/ 内部 include；对外的 CLI 入口是 run --until write。
#include <filesystem>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/measure/api.hpp"
#include "aiaomr/skeleton/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "pipeline_stages.hpp"

namespace aiaomr::cli {

// write 阶段产物：装配结果（含 lossy 原因与 score_doc）与写盘结果。
struct WriteStageOutput {
    assemble::LayoutResult layout;
    writers::WriteResult write;
};

// 装配 + 写出；assemble 的 lossy/warning 会并入 WriteResult（装配在前）。
// strict=true 且任一侧有损时返回 E_WRITE，且不产生文件。
common::Result<WriteStageOutput>
write_score(const skeleton::SkeletonResult& skeleton, const measure::MeasureResult& measures,
            const assemble::WriterMetadata& metadata, const std::filesystem::path& output_path,
            bool strict, const std::vector<measure::StaffSymbols>& staff_symbols = {});

// --until write 收尾：写 <out>/<song>.gp5、dump score_doc、发出 write.done 与 run.finished。
int run_write_stage(PipelineContext& context, const measure::MeasureResult& measures);

} // namespace aiaomr::cli
