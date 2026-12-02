#include "aiaomr/common/api.hpp"

#include <fstream>

#include <opencv2/imgcodecs.hpp>

#include "review_draw.hpp"

namespace aiaomr::common {

Result<void> write_review(const ReviewDoc& doc, const std::filesystem::path& stage_dir) {
    std::error_code fs_error;
    std::filesystem::create_directories(stage_dir, fs_error);
    if (fs_error) {
        return make_error(ErrorCode::kToolError,
                          "cannot create review dir: " + stage_dir.string());
    }

    Json annotations;
    annotations["schema_version"] = 1;
    annotations["layer"] = doc.layer;
    annotations["stage_dir"] = stage_dir.filename().string();
    annotations["items"] = Json::array();

    for (const auto& page : doc.pages) {
        if (page.image.empty()) {
            return make_error(ErrorCode::kImageInvalid, "review page has no image");
        }
        // 按页面原生像素出图：不做二次缩放，annotations 的 bbox/scale 与图同坐标。
        const cv::Mat canvas = detail::render_review_page(page);
        const std::filesystem::path out = stage_dir / page.file;
        const std::vector<int> params{cv::IMWRITE_PNG_COMPRESSION, 6};
        if (!cv::imwrite(out.string(), canvas, params)) {
            return make_error(ErrorCode::kToolError, "cannot write review png: " + out.string());
        }
        for (const auto& item : page.items) {
            Json entry;
            entry["image"] = page.file;
            entry["kind"] = item.kind;
            entry["bbox"] = Json::array(
                {item.bbox.x, item.bbox.y, item.bbox.x1(), item.bbox.y1()});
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

    std::ofstream out(stage_dir / "annotations.json", std::ios::binary);
    if (!out) {
        return make_error(ErrorCode::kToolError, "cannot write annotations.json");
    }
    out << annotations.dump(2) << "\n";
    return Result<void>{};
}

}  // namespace aiaomr::common
