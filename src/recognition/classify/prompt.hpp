#pragma once

// prompt 资产加载与渲染。稳定前缀来自 prompts/classify.md，可变后缀来自 prompts/suffix.md；
// 版本与 prefix sha256 记录在 prompts/versions.toml，加载时逐字节校验。
// 规范见 docs/spec/prompt_spec.md。

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "aiaomr/recognition/api.hpp"

namespace aiaomr::recognition::internal {

// 只允许出现在 suffix 模板里的变量；顺序即文档顺序。
inline constexpr std::string_view kSuffixWidth = "width";
inline constexpr std::string_view kSuffixHeight = "height";
inline constexpr std::string_view kSuffixPageIndex = "page_index";
inline constexpr std::size_t kSuffixMaxChars = 500;

inline constexpr std::string_view kPromptTableName = "recognition.classify";

struct PromptAssets {
    std::string prompt_id{kPromptTableName};
    std::string prefix;  // classify.md 原文
    std::string suffix_template;  // suffix.md 原文
    std::string version;
    std::string schema_version;
    std::string prefix_sha256;
};

// 默认为仓库内 src/recognition/prompts（支持从仓库根或 build 目录运行）。
std::filesystem::path default_prompts_dir();

// 读取并校验一个 prompts 目录（需含 classify.md/suffix.md/versions.toml）。
Result<PromptAssets> load_prompt_assets(const std::filesystem::path& prompts_dir);

// options.prompt_path 为空时用默认目录；为文件时取其父目录。
Result<PromptAssets> load_prompt_assets(const RecognizeOptions& options);

// 渲染可变后缀；page_index 为空时整行删除，不留空行。
Result<std::string> render_suffix(const std::string& suffix_template, int width, int height,
                                  std::optional<int> page_index);

std::string sha256_hex_of_text(std::string_view text);

// 校验 suffix 模板语法（store 加载时调用；render 侧实现）。
Result<void> validate_suffix_template(std::string_view template_text);

}  // namespace aiaomr::recognition::internal
