#include "write_stage.hpp"

#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"

namespace aiaomr::cli {
using common::ErrorCode;
using common::Result;

namespace {

std::string join_lossy(const std::vector<writers::LossyReason>& reasons) {
    std::string text;
    for (const writers::LossyReason& reason : reasons) {
        if (!text.empty()) {
            text += "; ";
        }
        text += reason.code + ": " + reason.message;
    }
    return text;
}

} // namespace

Result<WriteStageOutput> write_score(const skeleton::SkeletonResult& skeleton,
                                     const measure::MeasureResult& measures,
                                     const writers::WriterMetadata& metadata,
                                     const std::filesystem::path& output_path, bool strict,
                                     const std::vector<measure::StaffSymbols>& staff_symbols) {
    auto assembled = writers::assemble_layout(skeleton, measures, metadata, staff_symbols);
    if (!assembled) {
        return assembled.error();
    }
    WriteStageOutput output;
    output.layout = assembled.take();
    if (strict && !output.layout.lossy_reasons.empty()) {
        return common::make_error(ErrorCode::kWriteFailed,
                                  "strict 写出被拒绝，装配有损: " +
                                      join_lossy(output.layout.lossy_reasons));
    }
    writers::WriteOptions options;
    options.strict = strict;
    auto written = writers::write_gp5(output.layout.document, output_path, options);
    if (!written) {
        return written.error();
    }
    output.write = written.take();
    // 装配先于写层发生：装配的 warning/lossy 排在写层校验结果之前，保持原因顺序稳定。
    output.write.lossy_reasons.insert(output.write.lossy_reasons.begin(),
                                      output.layout.lossy_reasons.begin(),
                                      output.layout.lossy_reasons.end());
    output.write.warnings.insert(output.write.warnings.begin(), output.layout.warnings.begin(),
                                 output.layout.warnings.end());
    output.write.lossy = !output.write.lossy_reasons.empty();
    return output;
}

} // namespace aiaomr::cli
