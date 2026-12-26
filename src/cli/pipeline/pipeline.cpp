#include "pipeline.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "aiaomr/common/api.hpp"
#include "../core/config.hpp"
#include "../core/events.hpp"
#include "../core/options.hpp"
#include "../core/paths.hpp"
#include "pipeline_stages.hpp"
#include "../core/timing.hpp"

namespace aiaomr::cli {
namespace fs = std::filesystem;
using common::ErrorCode;
using common::Json;

int run_command(const RunOptions& run_in) {
    // --class 小写输入解析成功后归一化为 "P"/"V"/"S"：事件枚举（run.started 的 class）与
    // 流式净化（只认精确 "P"）都按大写口径，不再写原始值。
    RunOptions run = run_in;
    if (const auto normalized = normalized_class_arg(run.class_arg); normalized.has_value()) {
        run.class_arg = *normalized;
    } else {
        return fail_bad_arguments("--class must be auto|P|V|S", run.json);
    }
    // total 从进入 CLI 开始算：包含配置加载/读图，方便把各阶段耗时和用户感知墙钟对齐。
    const auto run_start = std::chrono::steady_clock::now();
    StageTimings timings;
    const fs::path base = fs::current_path();
    // 参数错误统一退出码 3：在进入读图/清理前校验完所有枚举与 review 路径，避免先做副作用再报错。
    if (run.until != "recognition" && run.until != "purify" && run.until != "skeleton" &&
        run.until != "staff" && run.until != "measure" && run.until != "write") {
        return fail_bad_arguments("--until must be recognition|purify|skeleton|staff|measure|write",
                                  run.json);
    }
    if (!run.rows_arg.empty() && !parse_rows(run.rows_arg).has_value()) {
        return fail_bad_arguments("--rows must be a comma list of staff|tab|number", run.json);
    }
    // provider 字符串与 config 无关，提前拒绝非法值（即使同时带 --class）。
    if (!is_valid_provider(run.provider)) {
        return fail_bad_arguments("--provider must be deepseek|stub (got: " + run.provider + ")",
                                  run.json);
    }
    if (!is_valid_review_group(run.review_group)) {
        return fail_bad_arguments(
            "--review-group must be single|P|V|S (got: " + run.review_group + ")", run.json);
    }
    fs::path review_root = run.review_root;
    if (run.review && review_root.empty()) {
        review_root = default_review_root();
    }
    if (!review_root.empty()) {
        std::string error;
        const std::optional<fs::path> resolved = resolve_review_root(review_root, base, &error);
        if (!resolved.has_value()) {
            return fail_bad_arguments(error, run.json);
        }
        review_root = *resolved;
    }
    common::Json explicit_config = common::Json::object();
    auto config_result = load_merged_config(run.configs, &explicit_config);
    if (!config_result) {
        return fail(config_result.error(), run.json);
    }
    const Json config = config_result.value();
    // stub_path 需要 config 值，所以放在 config 加载之后；仍在 review 清理/读图之前校验完。
    // --class 不跳过这里：带 --class 也要求 provider/stub_path 合法。
    auto recognition_options = recognition::load_options(config);
    if (!recognition_options) {
        return fail(recognition_options.error(), run.json);
    }
    const ProviderOptions provider_options =
        resolve_provider_options(run, recognition_options.value().stub_path, base);
    if (!provider_options.ok) {
        return fail_bad_arguments(provider_options.error, run.json);
    }

    std::vector<fs::path> image_paths = collect_images(run.input);
    if (image_paths.empty()) {
        return fail(
            common::make_error(ErrorCode::kInputError,
                               "--input found no images: " +
                                   (run.input.size() == 1
                                        ? run.input.front()
                                        : std::to_string(run.input.size()) + " file arguments")),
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

    const std::string song = run.song.empty() ? ascii_song_name(image_paths.front().stem().string())
                                              : ascii_song_name(run.song);
    const fs::path out_root = run.out;
    const fs::path dump_root = run.dump_dir.empty() ? out_root / "dump" : run.dump_dir;
    if (run.review) {
        // 每次 review 直接覆盖上一次：清理目标必须是受控根下 <review_root>/<group>/<song> 的严格
        // 子路径（group 白名单 + song 安全单段）；校验失败按参数错误拒绝，不删除任何东西。
        std::string error;
        if (!is_safe_review_unit_path(review_root, run.review_group, song, base, &error)) {
            return fail_bad_arguments(error, run.json);
        }
        if (!clean_review_unit(review_root, run.review_group, song, base, &error)) {
            // review 是辅助产物：清理失败不阻断主流程，但不静默。
            std::cerr << "aiaomr: warning: review 清理失败: " << error << "\n";
        }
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

    PipelineContext context(run, config, explicit_config, timings, run_start);
    context.song = song;
    context.image_paths = std::move(image_paths);
    context.dump_root = dump_root;
    context.review_root = review_root;
    context.review_index_root = review_root / run.review_group;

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
        // measure 阶段在 --until write 时继续接 write 阶段（装配 + native GP7 编码）。
        return run_measure_stage(context);
    }

    const int exit_code = finish_event(
        context,
        Json{{"song", song}, {"pages", context.purified.pages.size()}, {"until", "purify"}});
    if (!run.json) {
        std::cout << "run: song=" << song << " pages=" << context.purified.pages.size()
                  << " warnings=" << context.purified.report.warnings.size() << "\n";
    }
    return exit_code;
}

} // namespace aiaomr::cli
