#include "aiaomr/measure/api.hpp"

#include <filesystem>
#include <fstream>
#include <string>

#include "../internal.hpp"

// 中间导出：measure.json + measure_XXX.overlay.png。
// M3a 的 overlay 是无标注底图（检测证据在 M3b+ 才产生），但必须是可 decode、可复现的 PNG。

namespace aiaomr::measure {
namespace {

namespace fs = std::filesystem;

}  // namespace

namespace detail {

const skeleton::MeasureCrop* find_crop(const skeleton::SkeletonResult& skeleton, int index) {
    for (const skeleton::MeasureCrop& crop : skeleton.measures) {
        if (crop.index == index) {
            return &crop;
        }
    }
    return nullptr;
}

bool write_result_json(const MeasureResult& result, const fs::path& path) {
    if (!path.parent_path().empty()) {
        std::error_code ignored;
        fs::create_directories(path.parent_path(), ignored);
    }
    std::ofstream stream(path, std::ios::binary);
    if (!stream) {
        return false;
    }
    stream << common::write_json_string(to_json(result)) << "\n";
    return static_cast<bool>(stream);
}

bool write_result_overlays(const skeleton::SkeletonResult& skeleton, const MeasureResult& result,
                           const fs::path& dir) {
    std::error_code ignored;
    fs::create_directories(dir, ignored);
    bool ok = true;
    for (const MeasureData& data : result.measures) {
        const skeleton::MeasureCrop* crop = find_crop(skeleton, data.index);
        if (crop == nullptr || crop->image.empty()) {
            ok = false;
            continue;
        }
        const auto written = common::encode_png(crop->image, dir / overlay_file_name(data.index));
        ok = ok && static_cast<bool>(written);
    }
    return ok;
}

}  // namespace detail

void dump(const skeleton::SkeletonResult& skeleton, const MeasureResult& result,
          const common::DumpOptions& options) {
    std::error_code ignored;
    fs::create_directories(options.dir, ignored);
    if (options.json) {
        (void)detail::write_result_json(result, options.dir / "measure.json");
    }
    if (options.images) {
        (void)detail::write_result_overlays(skeleton, result, options.dir);
    }
}

}  // namespace aiaomr::measure
