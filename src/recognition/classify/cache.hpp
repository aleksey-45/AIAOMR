#pragma once

// 识别结果缓存。键 = sha256(原图像素+dims) + prompt_version + schema_version + model +
// string_count_hint + 缩略图版本；只缓存成功且通过 validate_profile 的 profile；
// 损坏/版本不符当 miss，失败不缓存。

#include <filesystem>
#include <optional>
#include <string>

#include "aiaomr/recognition/api.hpp"
#include "prompt.hpp"

namespace aiaomr::recognition::internal {

// 原图指纹：sha256(width, height, channels, pixels)；也用作 stub 目录文件名前缀。
std::string image_fingerprint(const common::Image& image);

std::string compute_cache_key(const common::Image& image, const PromptAssets& assets,
                              const RecognizeOptions& options, const std::string& model);

common::Json profile_to_json(const ImageProfile& profile);
Result<ImageProfile> profile_from_json(const common::Json& json);

// cache_dir 为空 / 文件不存在 / 内容损坏 / 校验失败 都返回 nullopt（miss）。
Result<std::optional<ImageProfile>> load_cached_profile(const std::filesystem::path& cache_dir,
                                                        const std::string& key);

Result<void> store_cached_profile(const std::filesystem::path& cache_dir, const std::string& key,
                                  const ImageProfile& profile);

}  // namespace aiaomr::recognition::internal
