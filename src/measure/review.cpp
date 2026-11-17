#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "internal.hpp"

// 人工审核导出（M3a 骨架）：平铺写 measure.json、measure_XXX.overlay.png 与
// annotations.measure.json。M3a 所有裁片都 abstain，所以 annotations 目前只记弃权；
// M3b+ 产生的 evidence 会按 manual_review_spec §1.5 的颜色落进同一份 JSON。

namespace aiaomr::measure {
namespace {

namespace fs = std::filesystem;

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
}

// 证据 kind -> 颜色（docs/spec/manual_review_spec.md §1.5）；未知 kind 用低置信黄。
std::string evidence_color(const std::string& kind) {
    if (kind == "tab_digit") {
        return "#F28C28";
    }
    if (kind == "head") {
        return "#FF0000";
    }
    if (kind == "stem") {
        return "#1E88E5";
    }
    if (kind == "beam") {
        return "#8E24AA";
    }
    if (kind == "flag") {
        return "#D81B60";
    }
    if (kind == "dot") {
        return "#FDD835";
    }
    if (kind == "rest") {
        return "#43A047";
    }
    if (kind == "tie") {
        return "#00ACC1";
    }
    return "#FFD400";
}

common::Json item_json(const std::string& image, const common::Rect& bbox,
                       const std::string& kind, const std::string& color,
                       const std::string& label, int measure,
                       const std::optional<std::string>& reason = std::nullopt,
                       const std::optional<double>& confidence = std::nullopt) {
    common::Json item;
    item["image"] = image;
    item["kind"] = kind;
    item["bbox"] = rect_json(bbox);
    item["color"] = color;
    item["label"] = label;
    item["measure"] = measure;
    item["confidence"] = confidence.has_value() ? common::Json(*confidence) : common::Json(nullptr);
    item["reason"] = reason.has_value() ? common::Json(*reason) : common::Json(nullptr);
    return item;
}

}  // namespace

void review_dump(const skeleton::SkeletonResult& skeleton, const MeasureResult& result,
                 const common::DumpOptions& options) {
    std::error_code ignored;
    fs::create_directories(options.dir, ignored);
    if (options.images) {
        (void)detail::write_result_overlays(skeleton, result, options.dir);
    }
    if (!options.json) {
        return;
    }
    (void)detail::write_result_json(result, options.dir / "measure.json");

    // 按显示格 index 排序，保证 annotations 可 diff、两跑一致。
    std::vector<const MeasureData*> sorted;
    sorted.reserve(result.measures.size());
    for (const MeasureData& data : result.measures) {
        sorted.push_back(&data);
    }
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const MeasureData* left, const MeasureData* right) {
                         return left->index < right->index;
                     });

    common::Json items = common::Json::array();
    for (const MeasureData* data : sorted) {
        const std::string image = detail::overlay_file_name(data->index);
        const skeleton::MeasureCrop* crop = detail::find_crop(skeleton, data->index);
        const common::Rect box =
            (crop != nullptr && !crop->image.empty())
                ? common::Rect{0, 0, crop->image.width, crop->image.height}
                : common::Rect{};
        if (data->abstain.has_value()) {
            items.push_back(item_json(image, box, "abstain", "#FF3B30",
                                      "abstain " + data->abstain->reason, data->index,
                                      data->abstain->reason, std::nullopt));
        }
        for (const Evidence& evidence : data->evidence) {
            items.push_back(item_json(image, evidence.box, evidence.kind,
                                      evidence_color(evidence.kind),
                                      evidence.kind + " conf=" + std::to_string(evidence.confidence),
                                      data->index, std::nullopt, evidence.confidence));
        }
    }

    common::Json annotations;
    annotations["schema_version"] = 1;
    annotations["layer"] = "measure";
    annotations["images_written"] = options.images;
    annotations["scale"] = 1.0;   // overlay 与裁片 1:1，不缩小存储
    annotations["items"] = std::move(items);
    std::ofstream stream(options.dir / "annotations.measure.json", std::ios::binary);
    if (stream) {
        stream << common::write_json_string(annotations) << "\n";
    }
}

}  // namespace aiaomr::measure
