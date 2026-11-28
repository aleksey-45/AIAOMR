#pragma once

// 页面收口：限最长边、重算 content、mask/seams 同步、拼接页追加。
#include <span>
#include <string>
#include <vector>

#include "aiaomr/purify/api.hpp"
#include "stitch/overlap.hpp"

namespace aiaomr::purify::detail {

std::string frame_source_id(int index);

PurifiedPage finalize_page(common::Image image, Mask mask, std::vector<int> seams,
                           std::vector<SystemOrigin> origins, std::string source_id,
                           const PurifyOptions& options, std::vector<PurifyWarning>& warnings);

void append_stitched_pages(const StitchOutput& stitched, std::span<const int> source_map,
                           const std::string& prefix, const PurifyOptions& options,
                           PurifiedSet& set);

}  // namespace aiaomr::purify::detail
