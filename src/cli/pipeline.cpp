#include "pipeline.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "config.hpp"
#include "events.hpp"
#include "options.hpp"
#include "paths.hpp"
#include "pipeline_stages.hpp"
#include "timing.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::ErrorCode;
using common::Json;

int run_command(const RunOptions& run) {
    // total 从进入 CLI 开始算：包含配置加载/读图，方便把各阶段耗时和用户感知墙钟对齐。
    const auto run_start = std::chrono::steady_clock::now();
    StageTimings timings;
    auto config_result = load_merged_config(run.config);
    if (!config_result) {
        return fail(config_result.error(), run.json);
    }
    const Json config = config_result.value();
    if (run.until != "recognition" && run.until != "purify" && run.until != "skeleton" &&
        run.until != "staff" && run.until != "measure" && run.until != "write") {
        const common::Error error = common::make_error(
            ErrorCode::kInputError,
            "--until must be recognition|purify|skeleton|staff|measure|write");
        return fail(error, run.json);
    }
    if (run.class_arg != "auto" && !parse_input_class(run.class_arg).has_value()) {
        const common::Error error =
            common::make_error(ErrorCode::kInputError, "--class must be auto|P|V|S");
        return fail(error, run.json);
    }

    std::vector<fs::path> image_paths = collect_images(run.input);
    if (image_paths.empty()) {
        return fail(common::make_error(ErrorCode::kInputError,
                                       "--input found no images: " +
                                           (run.input.size() == 1
                                                ? run.input.front()
                                                : std::to_string(run.input.size()) +
                                                      " file arguments")),
                    run.json);
    }
    // 多文件模式不接受目录：目录会静默丢掉顺序契约，直接报错比猜好。
    if (run.input.size() > 1 && image_paths.size() != run.input.size()) {
        return fail(common::make_error(
                        ErrorCode::kInputError,
                        "--input: " + std::to_string(run.input.size() - image_paths.size()) +
                            " argument(s) are not readable image files; a directory may only be "
                            "given alone"),
                    run.json);
    }

    const std::string song = run.song.empty()
                                 ? ascii_song_name(image_paths.front().stem().string())
                                 : ascii_song_name(run.song);
    const fs::path out_root = run.out;
    const fs::path dump_root = run.dump_dir.empty() ? out_root / "dump" : run.dump_dir;
    fs::path review_root = run.review_root;
    if (run.review && review_root.empty()) {
        review_root = fs::path("assessment") / "review" / timestamp_now();
    }

    // 单输入（目录/单文件）时维持字符串原样；多个文件时给数组，顺序即处理顺序。
    Json input_json = run.input.size() == 1 ? Json(run.input.front()) : Json(run.input);
    emit_event(run.json, "run.started",
               Json{{"input", std::move(input_json)},
                    {"song", song},
                    {"class", run.class_arg},
                    {"until", run.until},
                    {"provider", run.provider},
                    {"dump_level", dump_level_name(run.dump_level)},
                    {"review_level", review_level_name(run.review_level)},
                    {"review", run.review}});

    PipelineContext context(run, config, timings, run_start);
    context.song = song;
    context.image_paths = std::move(image_paths);
    context.dump_root = dump_root;
    context.review_root = review_root;

    // 阶段实现见 pipeline_stages.cpp / pipeline_measure_stages.cpp；
    // 这里只做编排、早退传播与收尾。各阶段返回退出码时 fail/finish 已写好事件。
    if (auto exit_code = run_recognition_purify_stage(context)) {
        return *exit_code;
    }
    if (run.until == "skeleton" || run.until == "staff" || run.until == "measure" ||
        run.until == "write") {
        if (auto exit_code = run_skeleton_stage(context)) {
            return *exit_code;
        }
        if (auto exit_code = run_staff_stage(context)) {
            return *exit_code;
        }
        // measure 阶段在 --until write 时继续接 write 阶段（装配 + native GP5 编码）。
        return run_measure_stage(context);
    }
    if (run.until != "purify") {
        return fail(common::make_error(ErrorCode::kNotImplemented,
                                       "later layers are not implemented yet (M4)"),
                    run.json);
    }

    finish_event(context, Json{{"song", song},
                               {"pages", context.purified.pages.size()},
                               {"until", "purify"}});
    if (!run.json) {
        std::cout << "run: song=" << song << " pages=" << context.purified.pages.size()
                  << " warnings=" << context.purified.report.warnings.size() << "\n";
    }
    return 0;
}

}  // namespace aiaomr::cli
