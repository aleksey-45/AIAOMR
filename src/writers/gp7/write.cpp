#include "aiaomr/writers/api.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

#include "gpif.hpp"
#include "zip.hpp"

// Guitar Pro 7/8（.gp）写出入口：校验 -> 投影 -> strict 判定 -> GPIF/ZIP -> 原子落盘。
// 容器与 GPIF 结构见 gpif.cpp / zip.cpp；结构已由 Python 原型在 alphaTab 1.9.0 与
// MuseScore 4.7.8 读回验证（build/tmp/migration_phase0）。
//
// 写层行为：validate_score（tracks 非空时按 options.tracks 选择）+ GP7 格式校验；slur 写
// Beat 级 <Legato origin/destination> 链（按端点 voice 过滤中间拍；端点 voice 不同/重叠合并
// 才 lossy；slur 范围非法由 validate_score 直接拒绝）；有损内容（slur lossy、key 冲突、ghost/
// slide/dead/barline/repeat/navigation/未匹配 tie/key 未知/空拍等）逐条 warning +
// LossyReason（未知谱号/非 TAB 调弦占位只 warning）；strict 时有损先拒绝且不落盘；先写
// <path>.tmp 再原子改名；失败清理临时文件。
// GP7 不设 7 轨/虚拟 6 弦音域上限。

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

// 原子写出：先写 <path>.tmp 再改名；失败清理临时文件。
Result<void> write_file(const std::filesystem::path& path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return common::make_error(ErrorCode::kWriteFailed, "无法写临时文件: " + path.string());
    }
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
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

Result<WriteResult> write_gp7(const assemble::ScoreDocument& document,
                              const std::filesystem::path& output_path,
                              const WriteOptions& options) {
    const std::span<const common::TrackId> selection(options.tracks);
    // 模型校验：默认 target 路径用 1 参重载（保持旧目标单轨 warning/lossy 文案与顺序）；
    // 显式轨道列表用多轨重载（errors 仍全轨检查）。GP7 格式范围（tempo/program 等）追加在后。
    assemble::ScoreValidation validation = selection.empty()
                                               ? assemble::validate_score(document)
                                               : assemble::validate_score(document, selection);
    std::vector<std::string> errors = std::move(validation.errors);
    for (std::string& error : detail::validate_gp7_format(document, selection)) {
        errors.push_back(std::move(error));
    }
    if (!errors.empty()) {
        return common::make_error(ErrorCode::kWriteFailed, join(errors));
    }
    // 投影先于 strict 判定：slur lossy/key 未知/ghost 等投影 lossy 必须能被 strict 拦住。
    auto projected = detail::project_gp7(document, selection);
    if (!projected) {
        return projected.error();
    }
    detail::Gp7Projection projection = projected.take();

    // 导航记号 GP7 Phase 1 不写：写层补 warning + lossy，排在校验 lossy 之前。
    std::vector<std::string> warnings;
    std::vector<assemble::LossyReason> lossy_reasons;
    if (!document.navigations.empty()) {
        std::string message =
            "导航记号未写出（" + std::to_string(document.navigations.size()) + " 处）";
        warnings.push_back(message);
        lossy_reasons.push_back(assemble::LossyReason{"navigation_dropped", message});
    }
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

    std::string xml = detail::build_gpif(document, projection);
    std::vector<std::pair<std::string, std::string>> entries;
    entries.emplace_back("VERSION", "7.0");
    entries.emplace_back("Content/", "");
    entries.emplace_back("Content/PartConfiguration",
                         detail::build_part_configuration(projection.tracks));
    entries.emplace_back("Content/score.gpif", std::move(xml));
    const std::string bytes = detail::build_zip(entries);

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
    if (auto written = write_file(temporary, bytes); !written) {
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
    result.bytes = bytes.size();
    result.measures = static_cast<int>(document.measures.size());
    result.tracks = static_cast<int>(projection.tracks.size());
    result.incomplete_beats = validation.incomplete_beats;
    result.warnings = std::move(warnings);
    result.lossy = !lossy_reasons.empty();
    result.lossy_reasons = std::move(lossy_reasons);
    return result;
}

} // namespace aiaomr::writers
