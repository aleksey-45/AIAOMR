#include "aiaomr/writers/api.hpp"

#include <cstdint>
#include <fstream>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "gp5/encode.hpp"
#include "gp5/project.hpp"
#include "gp5/validate_format.hpp"

namespace aiaomr::writers {
namespace {

using common::ErrorCode;

std::string join(const std::vector<std::string>& items) {
    std::string text;
    for (const std::string& item : items) {
        if (!text.empty()) {
            text += "; ";
        }
        text += item;
    }
    return text;
}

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

Result<void> write_file(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return common::make_error(ErrorCode::kWriteFailed, "无法写临时文件: " + path.string());
    }
    file.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
    file.flush();
    file.close();
    if (!file) {
        return common::make_error(ErrorCode::kWriteFailed, "写临时文件失败: " + path.string());
    }
    return {};
}

Result<void> commit_file(const std::filesystem::path& temporary,
                         const std::filesystem::path& target) {
#ifdef _WIN32
    if (!MoveFileExW(temporary.wstring().c_str(), target.wstring().c_str(),
                     MOVEFILE_REPLACE_EXISTING)) {
        return common::make_error(ErrorCode::kWriteFailed, "原子改名失败: " + target.string());
    }
    return {};
#else
    std::error_code error;
    std::filesystem::rename(temporary, target, error);
    if (error) {
        return common::make_error(ErrorCode::kWriteFailed, "原子改名失败: " + error.message());
    }
    return {};
#endif
}

} // namespace

Result<WriteResult> write_gp5(const assemble::ScoreDocument& document,
                              const std::filesystem::path& output_path,
                              const WriteOptions& options) {
    const std::span<const common::TrackId> selection(options.tracks);
    // 模型校验：默认 target 路径用 1 参重载（保持旧目标单轨 warning/lossy 文案与顺序）；
    // 显式轨道列表（多轨/all/ids）用多轨重载（按所选轨汇总；errors 仍全轨检查）。
    assemble::ScoreValidation validation = selection.empty()
                                               ? assemble::validate_score(document)
                                               : assemble::validate_score(document, selection);
    // 模型不变量（assemble）在前，GP5 可表示范围（writers/gp5）追加在后。
    std::vector<std::string> errors = std::move(validation.errors);
    for (std::string& error : detail::validate_gp5_format(document, selection)) {
        errors.push_back(std::move(error));
    }
    if (!errors.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, join(errors));
    }
    // 投影（实音/全局实调 key/虚拟 7 弦网格/通道与 program/逐轨小节）先于 strict 判定：
    // key_unknown 等投影 lossy 必须能被 strict 拦住且不落盘。
    auto projected = detail::project_gp5(document, selection);
    if (!projected) {
        return projected.error();
    }
    detail::Gp5Projection projection = projected.take();
    // 导航记号 GP5 表达不了：由写层补等价 warning + lossy（装配不再记）；排在校验 lossy
    // 之前，保持 write_score 对外 code/warning 顺序与改前一致。
    std::vector<std::string> warnings;
    std::vector<assemble::LossyReason> lossy_reasons;
    if (!document.navigations.empty()) {
        std::string message =
            "导航记号未写出（" + std::to_string(document.navigations.size()) + " 处）";
        warnings.push_back(message);
        lossy_reasons.push_back(assemble::LossyReason{"navigation_dropped", message});
    }
    // 投影 lossy（实调 key 未知占位）排在导航之后、校验 lossy 之前。
    warnings.insert(warnings.end(), projection.warnings.begin(), projection.warnings.end());
    lossy_reasons.insert(lossy_reasons.end(), projection.lossy_reasons.begin(),
                         projection.lossy_reasons.end());
    warnings.insert(warnings.end(), validation.warnings.begin(), validation.warnings.end());
    lossy_reasons.insert(lossy_reasons.end(), validation.lossy_reasons.begin(),
                         validation.lossy_reasons.end());
    // strict：有损即拒绝，且必须在落盘前判断（不留半成品）。
    if (options.strict && !lossy_reasons.empty()) {
        return common::make_error(ErrorCode::kWriteFailed,
                                  "strict 写出被拒绝，文件有损: " + join_codes(lossy_reasons));
    }
    auto bytes = detail::encode_gp5(document.header, projection);
    if (!bytes) {
        return bytes.error();
    }
    const std::filesystem::path parent = output_path.parent_path();
    if (!parent.empty()) {
        std::error_code error;
        std::filesystem::create_directories(parent, error);
        if (error) {
            return common::make_error(ErrorCode::kWriteFailed,
                                      "无法创建输出目录: " + parent.string());
        }
    }
    std::filesystem::path temporary = output_path;
    temporary += ".tmp";
    if (auto written = write_file(temporary, bytes.value()); !written) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return written.error();
    }
    if (auto committed = commit_file(temporary, output_path); !committed) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        return committed.error();
    }
    WriteResult result;
    result.output_path = output_path.string();
    result.bytes = bytes.value().size();
    result.measures = static_cast<int>(document.measures.size());
    result.tracks = static_cast<int>(projection.tracks.size());
    result.incomplete_beats = validation.incomplete_beats;
    result.warnings = std::move(warnings);
    result.lossy = !lossy_reasons.empty();
    result.lossy_reasons = std::move(lossy_reasons);
    return result;
}

Result<WriteResult> write_score(const assemble::LayoutResult& layout,
                                const std::filesystem::path& output_path,
                                const WriteOptions& options) {
    // strict 先判装配有损：装配阶段已丢失的信息不可能靠写层补回，且必须在落盘前拒绝。
    if (options.strict && !layout.lossy_reasons.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, "strict 写出被拒绝，装配有损: " +
                                                               join_codes(layout.lossy_reasons));
    }
    auto written = write_gp5(layout.document, output_path, options);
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
