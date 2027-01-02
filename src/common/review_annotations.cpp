#include "aiaomr/common/api.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "review/internal.hpp"

// review 绘制的公共入口/编排：画布准备、item 缩放、按顺序调用 items/legend/footer。
// 具体图元与 item 分派见 review/ 下的 canvas/tint/items/overlay.cpp。
namespace aiaomr::common::detail {
namespace {

void draw_review_overlays(cv::Mat& canvas, const ReviewPage& page) {
    for (const auto& item : page.items) {
        draw_item(canvas, item);
    }
    // 标签仍全部在几何之后绘制；已占用标签矩形只在本页内累积，用于互叠避让。
    std::vector<cv::Rect> occupied_labels;
    for (const auto& item : page.items) {
        draw_label(canvas, item, occupied_labels);
    }
    if (page.draw_legend) {
        draw_legend(canvas, page.items);
    }
    draw_footer(canvas, page.footer);
}

} // namespace

cv::Mat render_review_page(const ReviewPage& page, double* draw_ms) {
    const auto render_start = std::chrono::steady_clock::now();
    cv::Mat rgb(page.image.height, page.image.width, page.image.channels == 3 ? CV_8UC3 : CV_8UC1,
                const_cast<uint8_t*>(page.image.pixels.data()));
    cv::Mat canvas;
    if (page.image.channels == 3) {
        cv::cvtColor(rgb, canvas, cv::COLOR_RGB2BGR);
    } else {
        cv::cvtColor(rgb, canvas, cv::COLOR_GRAY2BGR);
    }
    draw_review_overlays(canvas, page);
    if (draw_ms != nullptr) {
        *draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             render_start)
                       .count();
    }
    return canvas;
}

cv::Mat render_review_page_in_place(ReviewPage& page, double* draw_ms) {
    const auto render_start = std::chrono::steady_clock::now();
    cv::Mat canvas;
    if (page.image.channels == 3) {
        // RGB→BGR 与 cvtColor(COLOR_RGB2BGR) 逐字节相同：只交换每像素 R/B，不分配新画布。
        for (int y = 0; y < page.image.height; ++y) {
            uint8_t* row =
                page.image.pixels.data() + static_cast<std::size_t>(y) * page.image.stride();
            for (int x = 0; x < page.image.width; ++x) {
                std::swap(row[static_cast<std::size_t>(x) * 3],
                          row[static_cast<std::size_t>(x) * 3 + 2]);
            }
        }
        canvas = cv::Mat(page.image.height, page.image.width, CV_8UC3, page.image.pixels.data());
    } else {
        cv::Mat gray(page.image.height, page.image.width, CV_8UC1,
                     const_cast<uint8_t*>(page.image.pixels.data()));
        cv::cvtColor(gray, canvas, cv::COLOR_GRAY2BGR);
    }
    draw_review_overlays(canvas, page);
    if (draw_ms != nullptr) {
        *draw_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             render_start)
                       .count();
    }
    return canvas;
}

} // namespace aiaomr::common::detail

namespace aiaomr::common {

namespace {

// 单页 PNG 输出结果：渲染/编码在 worker 内完成，错误与统计由调用方按页序归并（与串行同优先级）。
struct ImageOutcome {
    bool empty_image{false};
    bool write_failed{false};
    double draw_ms{0.0};
};

// 可选几何字段与 staff.json dump 同口径：点一律 [[x, y], ...]（4 位小数）；
// 仅在 item 实际带几何时写出，旧 annotations（无几何字段）仍为合法 v1。
template <typename Points> Json review_points_json(const Points& points) {
    Json array = Json::array();
    for (const common::PointF& point : points) {
        array.push_back(Json::array({json_number(point.x), json_number(point.y)}));
    }
    return array;
}

template <bool Consume, typename Doc>
Result<ReviewRenderStats> write_review_impl(Doc& doc, const std::filesystem::path& stage_dir,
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
        return make_error(ErrorCode::kToolError, "cannot create review dir: " + stage_dir.string());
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

    // 页与页互不依赖：渲染+PNG 编码并行（annotations 仍按页序在下面构建/写出；统计按页序
    // 归并，错误取页序最早者，与串行路径一致）。png 压缩参数与逐页字节不变。
    if (options.images) {
        std::vector<ImageOutcome> outcomes(doc.pages.size());
        detail::parallel_for_outputs(doc.pages.size(), [&](std::size_t index) {
            auto& page = doc.pages[index];
            ImageOutcome& outcome = outcomes[index];
            if (page.image.empty()) {
                outcome.empty_image = true;
                return;
            }
            double draw_ms = 0.0;
            cv::Mat canvas;
            if constexpr (Consume) {
                // 消费式：3 通道页图原地转 BGR 并直接作画布；1 通道仍新建 GRAY2BGR 画布。
                canvas = page.image.channels == 3
                             ? detail::render_review_page_in_place(page, &draw_ms)
                             : detail::render_review_page(page, &draw_ms);
            } else {
                canvas = detail::render_review_page(page, &draw_ms);
            }
            const std::filesystem::path out = stage_dir / page.file;
            const std::vector<int> params{cv::IMWRITE_PNG_COMPRESSION, 6};
            const bool written = cv::imwrite(out.string(), canvas, params);
            if constexpr (Consume) {
                // 页图像素只服务本次渲染：写完即释放（保留 width/height 供 annotations 夹紧）。
                canvas.release();
                std::vector<uint8_t>().swap(page.image.pixels);
            }
            if (!written) {
                outcome.write_failed = true;
                return;
            }
            outcome.draw_ms = draw_ms;
        });
        for (std::size_t index = 0; index < outcomes.size(); ++index) {
            const ImageOutcome& outcome = outcomes[index];
            if (outcome.empty_image) {
                return make_error(ErrorCode::kImageInvalid, "review page has no image");
            }
            if (outcome.write_failed) {
                return make_error(ErrorCode::kToolError,
                                  "cannot write review png: " +
                                      (stage_dir / doc.pages[index].file).string());
            }
            stats.total_ms += outcome.draw_ms;
            ++stats.pages;
        }
    }

    if (options.annotations) {
        for (const auto& page : doc.pages) {
            // JSON bbox 与 PNG 同口径：裁剪到画布 [0,width]×[0,height]，越界框不写原始坐标。
            const int width = page.image.width;
            const int height = page.image.height;
            for (const auto& item : page.items) {
                Json entry;
                entry["image"] = page.file;
                entry["kind"] = item.kind;
                const int x0 = std::clamp(item.bbox.x, 0, width);
                const int y0 = std::clamp(item.bbox.y, 0, height);
                const int x1 = std::clamp(item.bbox.x1(), 0, width);
                const int y1 = std::clamp(item.bbox.y1(), 0, height);
                entry["bbox"] = Json::array({x0, y0, x1, y1});
                entry["scale"] = 1.0;
                entry["color"] = item.color;
                entry["label"] = item.label;
                if (item.confidence.has_value()) {
                    entry["confidence"] = json_number(*item.confidence);
                }
                if (item.reason.has_value()) {
                    entry["reason"] = *item.reason;
                }
                if (item.angle_deg != 0.0 || item.ellipse_axes.has_value()) {
                    entry["angle_deg"] = json_number(item.angle_deg);
                }
                if (item.ellipse_axes.has_value()) {
                    entry["ellipse_axes"] = Json::array(
                        {json_number(item.ellipse_axes->x), json_number(item.ellipse_axes->y)});
                }
                if (item.quad.has_value()) {
                    entry["quad"] = review_points_json(*item.quad);
                }
                if (item.polyline.has_value()) {
                    entry["polyline"] = review_points_json(*item.polyline);
                }
                if (item.points.has_value()) {
                    entry["points"] = review_points_json(*item.points);
                }
                annotations["items"].push_back(std::move(entry));
            }
        }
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

} // namespace

Result<ReviewRenderStats> write_review(const ReviewDoc& doc, const std::filesystem::path& stage_dir,
                                       const ReviewWriteOptions& options) {
    return write_review_impl<false>(doc, stage_dir, options);
}

Result<ReviewRenderStats> write_review_moving(ReviewDoc& doc,
                                              const std::filesystem::path& stage_dir,
                                              const ReviewWriteOptions& options) {
    return write_review_impl<true>(doc, stage_dir, options);
}

} // namespace aiaomr::common
