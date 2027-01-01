#pragma once

// CLI 的 write 阶段（产品路径）：assemble_layout -> native GP7 编码，不读图。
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

// --write-tracks 语义映射（T19B）：target=空（默认 target 轨）；all=文档全部轨（顺序）；
// ids=显式列表（未知 id / 空列表报 E_WRITE；不自动补 target）。产品由 write_score 调用。
common::Result<std::vector<common::TrackId>>
resolve_write_tracks(const WriteTrackSelection& write_tracks,
                     const assemble::ScoreDocument& document);

// 装配 + 写出；assemble 的 lossy/warning 会并入 WriteResult（装配在前）。
// strict=true 且任一侧有损时返回 E_WRITE，且不产生文件。
// staff_rows：T19B 传入的 T17 逐行内容（非目标轨）；write_tracks：--write-tracks 选择
// （target=默认 target 轨；all=文档全部轨；ids=显式 TrackId，未知 id 报 E_WRITE）。
common::Result<WriteStageOutput>
write_score(const skeleton::SkeletonResult& skeleton, const measure::MeasureResult& measures,
            const assemble::WriterMetadata& metadata, const std::filesystem::path& output_path,
            bool strict, const std::vector<measure::StaffSymbols>& staff_symbols = {},
            const std::vector<measure::StaffRowSymbols>& staff_rows = {},
            const WriteTrackSelection& write_tracks = {});

// --until write 收尾：写 <out>/<song>.gp、dump score_doc、发出 write.done 与 run.finished。
int run_write_stage(PipelineContext& context, const measure::MeasureResult& measures);

} // namespace aiaomr::cli
