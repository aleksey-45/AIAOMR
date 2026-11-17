#include "aiaomr/measure/api.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "internal.hpp"
#include "tab_digits.hpp"

// 人工审核导出：平铺写 measure.json、measure_XXX.overlay.png 与 annotations.measure.json。
// M3b 起 annotations 里的 TAB 证据项带弦号/品数标签（"s=2 f=5" / "tie s=1 f=3"），
// 颜色按 manual_review_spec §1.5；不可读块保留原因码，不猜。

namespace aiaomr::measure {
namespace {

namespace fs = std::filesystem;

common::Json rect_json(const common::Rect& rect) {
    return common::Json::array({rect.x, rect.y, rect.x1(), rect.y1()});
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

bool same_box(const common::Rect& left, const common::Rect& right) {
    return left.x == right.x && left.y == right.y && left.width == right.width &&
           left.height == right.height;
}

// 证据项标签：可读块给弦号/品数（与 manual_review_spec §5 示例一致），不可读给原因码。
std::string evidence_label(const Evidence& evidence, const detail::TabScan& scan) {
    for (const detail::TabBlock& block : scan.blocks) {
        if (!same_box(block.box, evidence.box)) {
            continue;
        }
        if (block.readable) {
            std::string label = block.tied ? "tie " : "";
            label += "s=" + std::to_string(block.string) + " f=" + std::to_string(block.value);
            return label;
        }
        return "abstain " + block.reason;
    }
    return evidence.kind;
}

}  // namespace

void review_dump(const MeasureResult& result, const common::DumpOptions& options) {
    std::error_code ignored;
    fs::create_directories(options.dir, ignored);
    if (options.images) {
        (void)detail::write_result_overlays(result, options.dir);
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
        const MeasureFrame* frame = detail::find_frame(result, data->index);
        const common::Rect box =
            (frame != nullptr && !frame->image.empty())
                ? common::Rect{0, 0, frame->image.width, frame->image.height}
                : common::Rect{};
        detail::TabScan scan;
        if (frame != nullptr && !frame->image.empty()) {
            MeasureContext context;
            context.strings = static_cast<int>(frame->tab_lines.size());
            context.ticks_per_beat = 1;
            context.beats_per_measure = 1;
            context.video_scale = false;
            context.deg = frame->deg;
            scan = detail::scan_tab_digits(frame->image, frame->tab_lines, context, ReadOptions{});
        }
        if (data->abstain.has_value()) {
            items.push_back(item_json(image, box, "abstain", "#FF3B30",
                                      "abstain " + data->abstain->reason, data->index,
                                      data->abstain->reason, std::nullopt));
        }
        for (const Evidence& evidence : data->evidence) {
            items.push_back(item_json(image, evidence.box, evidence.kind,
                                      detail::evidence_color(evidence.kind),
                                      evidence_label(evidence, scan), data->index,
                                      std::nullopt, evidence.confidence));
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
