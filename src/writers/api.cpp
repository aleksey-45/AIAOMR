#include "aiaomr/writers/api.hpp"

#include <string>
#include <utility>
#include <vector>

namespace aiaomr::writers {
namespace {

using common::ErrorCode;

std::string join_codes(const std::vector<assemble::LossyReason>& reasons) {
    std::string text;
    for (const assemble::LossyReason& reason : reasons) {
        if (!text.empty()) {
            text += "; ";
        }
        text += reason.code + ": " + reason.message;
    }
    return text;
}

} // namespace

Result<WriteResult> write_score(const assemble::LayoutResult& layout,
                                const std::filesystem::path& output_path,
                                const WriteOptions& options) {
    // strict 先判装配有损：装配阶段已丢失的信息不可能靠写层补回，且必须在落盘前拒绝。
    if (options.strict && !layout.lossy_reasons.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, "strict 写出被拒绝，装配有损: " +
                                                               join_codes(layout.lossy_reasons));
    }
    auto written = write_gp7(layout.document, output_path, options);
    if (!written) {
        return written.error();
    }
    WriteResult result = written.take();
    // 装配先于写层发生：装配的 warning/lossy 排在写层校验结果之前，保持原因顺序稳定。
    result.lossy_reasons.insert(result.lossy_reasons.begin(), layout.lossy_reasons.begin(),
                                layout.lossy_reasons.end());
    result.warnings.insert(result.warnings.begin(), layout.warnings.begin(), layout.warnings.end());
    result.lossy = !result.lossy_reasons.empty();
    return result;
}

Result<ScoreWriteResult>
write_score(const skeleton::SkeletonResult& skeleton, const measure::MeasureResult& measures,
            const assemble::WriterMetadata& metadata, const std::filesystem::path& output_path,
            const WriteOptions& options, const std::vector<measure::StaffSymbols>& staff_symbols,
            const std::vector<measure::StaffRowSymbols>& staff_rows) {
    auto assembled =
        assemble::assemble_layout(skeleton, measures, metadata, staff_symbols, staff_rows);
    if (!assembled) {
        return assembled.error();
    }
    ScoreWriteResult result;
    result.layout = assembled.take();
    auto written = write_score(result.layout, output_path, options);
    if (!written) {
        return written.error();
    }
    result.write = written.take();
    return result;
}

} // namespace aiaomr::writers
