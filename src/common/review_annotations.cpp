#include "aiaomr/common/api.hpp"

#include <fstream>
#include <string>

#include <opencv2/imgcodecs.hpp>

#include "review_draw.hpp"

namespace aiaomr::common {

Result<ReviewRenderStats> write_review(const ReviewDoc& doc, const std::filesystem::path& stage_dir,
                                       const ReviewWriteOptions& options) {
    ReviewRenderStats stats;
    if (!options.images && !options.annotations) {
        return stats;
    }
    // 未知 kind 先报错：避免渲染静默退化成“只画 label”。校验在落盘前，失败不产生半成品。
    for (const auto& page : doc.pages) {
        for (const auto& item : page.items) {
            if (!detail::review_item_kind_known(item.kind)) {
                return make_error(ErrorCode::kToolError, "unknown review item kind: " + item.kind);
            }
        }
    }
    std::error_code fs_error;
    std::filesystem::create_directories(stage_dir, fs_error);
    if (fs_error) {
        return make_error(ErrorCode::kToolError,
                          "cannot create review dir: " + stage_dir.string());
    }

    const std::filesystem::path annotations_path = stage_dir / "annotations.json";
    std::error_code exists_error;
    const bool append_existing = options.annotations && options.append_annotations &&
                                 std::filesystem::is_regular_file(annotations_path, exists_error);
    Json annotations;
    if (append_existing) {
        // 窗口化逐窗写出：保留既有 header（schema_version/layer/stage_dir），只把本窗口
        // items 接到尾部。既有文件损坏或结构不符时明确报错，不能静默覆盖丢前窗。
        auto loaded = parse_json_file(annotations_path);
        if (!loaded) {
            return make_error(ErrorCode::kToolError,
                              "cannot append review annotations: " + loaded.error().message);
        }
        annotations = std::move(loaded.value());
        if (!annotations.is_object() || !annotations.contains("items") ||
            !annotations["items"].is_array()) {
            return make_error(ErrorCode::kToolError,
                              "cannot append review annotations: malformed " +
                                  annotations_path.string());
        }
    } else {
        annotations["schema_version"] = 1;
        annotations["layer"] = doc.layer;
        annotations["stage_dir"] = stage_dir.filename().string();
        annotations["items"] = Json::array();
    }

    for (const auto& page : doc.pages) {
        // annotations-only（images=false）允许 metadata-only 页（窗口化后页图已释放）：
        // 标注全由 items/元数据决定；需要渲染 PNG 时才要求页图像素。
        if (options.images && page.image.empty()) {
            return make_error(ErrorCode::kImageInvalid, "review page has no image");
        }
        if (options.images) {
            // 按页面原生像素出图：不做二次缩放，annotations 的 bbox/scale 与图同坐标。
            double draw_ms = 0.0;
            const cv::Mat canvas = detail::render_review_page(page, &draw_ms);
            stats.total_ms += draw_ms;
            ++stats.pages;
            const std::filesystem::path out = stage_dir / page.file;
            const std::vector<int> params{cv::IMWRITE_PNG_COMPRESSION, 6};
            if (!cv::imwrite(out.string(), canvas, params)) {
                return make_error(ErrorCode::kToolError,
                                  "cannot write review png: " + out.string());
            }
        }
        if (options.annotations) {
            for (const auto& item : page.items) {
                Json entry;
                entry["image"] = page.file;
                entry["kind"] = item.kind;
                entry["bbox"] =
                    Json::array({item.bbox.x, item.bbox.y, item.bbox.x1(), item.bbox.y1()});
                entry["scale"] = 1.0;
                entry["color"] = item.color;
                entry["label"] = item.label;
                if (item.confidence.has_value()) {
                    entry["confidence"] = *item.confidence;
                }
                if (item.reason.has_value()) {
                    entry["reason"] = *item.reason;
                }
                annotations["items"].push_back(std::move(entry));
            }
        }
    }

    if (options.annotations) {
        // 走共享写盘 helper：打开成功但写入失败（磁盘满/配额）也必须报错，不能留下截断 JSON
        // 却返回成功 stats（CLI 的 review.write_failed / 退出码依赖这里的错误）。
        if (auto written =
                write_text_file(stage_dir / "annotations.json", annotations.dump(2) + "\n");
            !written) {
            return written.error();
        }
    }
    return stats;
}

}  // namespace aiaomr::common
