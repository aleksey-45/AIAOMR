#include "options.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include <CLI/CLI.hpp>

#include "aiaomr/assemble/api.hpp"
#include "aiaomr/common/api.hpp"
#include "aiaomr/writers/api.hpp"
#include "../core/config.hpp"
#include "events.hpp"
#include "../core/paths.hpp"
#include "../core/timing.hpp"
#include "../pipeline/pipeline_stages.hpp"

namespace aiaomr::cli {
namespace {

constexpr const char* kVersion = "0.5.2";

} // namespace

std::optional<recognition::InputClass> parse_input_class(const std::string& text) {
    if (text == "P" || text == "p") {
        return recognition::InputClass::kP;
    }
    if (text == "V" || text == "v") {
        return recognition::InputClass::kV;
    }
    if (text == "S" || text == "s") {
        return recognition::InputClass::kS;
    }
    return std::nullopt;
}

std::optional<std::string> normalized_class_arg(const std::string& text) {
    if (text == "auto") {
        return text;
    }
    const std::optional<recognition::InputClass> parsed = parse_input_class(text);
    if (!parsed.has_value()) {
        return std::nullopt;
    }
    return std::string(recognition::input_class_name(*parsed));
}

const char* dump_level_name(DumpLevel level) {
    switch (level) {
    case DumpLevel::kJson:
        return "json";
    case DumpLevel::kEval:
        return "eval";
    case DumpLevel::kCore:
        return "core";
    case DumpLevel::kCrops:
        return "crops";
    case DumpLevel::kFull:
        return "full";
    }
    return "full";
}

const char* review_level_name(ReviewLevel level) {
    return level == ReviewLevel::kMinimal ? "minimal" : "full";
}

std::optional<DumpLevel> parse_dump_level(const std::string& text) {
    if (text == "json") {
        return DumpLevel::kJson;
    }
    if (text == "eval") {
        return DumpLevel::kEval;
    }
    if (text == "core") {
        return DumpLevel::kCore;
    }
    if (text == "crops") {
        return DumpLevel::kCrops;
    }
    if (text == "full") {
        return DumpLevel::kFull;
    }
    return std::nullopt;
}

std::optional<ReviewLevel> parse_review_level(const std::string& text) {
    if (text == "minimal") {
        return ReviewLevel::kMinimal;
    }
    if (text == "full") {
        return ReviewLevel::kFull;
    }
    return std::nullopt;
}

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
    if (!run.rows_arg.empty()) {
        auto row_plan = parse_row_plan(run.rows_arg);
        if (!row_plan) {
            return fail_bad_arguments(row_plan.error().message, run.json);
        }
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

    // 阶段实现见 pipeline_stages.cpp / pipeline_measure_stages.cpp；这里只做编排与早退。
    if (run.until == "recognition") {
        // --until recognition：识别后早退，不保留页图、不净化；dump/report/事件与旧路径一致。
        if (auto exit_code = run_recognition_purify_stage(context)) {
            return *exit_code;
        }
        return kExitCodeOk;
    }
    // --until purify 与 skeleton|staff|measure|write 统一走窗口化流水线：
    // P/auto→P 在识别净化循环内逐窗融合（restack 在 purify_finish 后按窗口消费）；
    // V/S/auto→V/S 批量净化后按 K 页窗口消费；purify 的 dump/report/review 与各阶段事件
    // 在窗口/收尾按批处理顺序落盘与补发。
    return run_window_stages(context);
}

int write_command(const std::string& score_doc_path, const fs::path& out, const fs::path& dump_dir,
                  int repeat, bool json_mode, bool strict) {
    assemble::ScoreDocument document;
    {
        // JSON DOM 与 ScoreDocument 都活着会推高峰值内存；转完立刻释放 DOM。
        auto parsed = common::parse_json_file(score_doc_path);
        if (!parsed) {
            return fail(parsed.error(), json_mode);
        }
        auto converted = assemble::from_json(parsed.value());
        if (!converted) {
            return fail(converted.error(), json_mode);
        }
        document = converted.take();
    }

    emit_event(json_mode, "write.started",
               Json{{"score_doc", score_doc_path}, {"out", out.string()}, {"strict", strict}});
    if (!dump_dir.empty()) {
        if (auto dumped =
                assemble::dump(document, common::DumpOptions{dump_dir / "writers", false, true});
            !dumped) {
            return fail(dumped.error(), json_mode);
        }
    }

    writers::WriteOptions options;
    options.strict = strict;
    auto result = writers::write_gp7(document, out, options);
    if (!result) {
        return fail(result.error(), json_mode);
    }
    writers::WriteResult last = result.take();
    for (int index = 1; index < repeat; ++index) {
        auto again = writers::write_gp7(document, out, options);
        if (!again) {
            return fail(again.error(), json_mode);
        }
        last = again.take();
    }
    // 与 run --until write 的 write.done 共用同一份写出摘要（同源字段）；write 子命令在
    // --repeat>1 时多 repeat。--json 只发 write.started/write.done/run.failed（无 run.finished）。
    emit_event(json_mode, "write.done", write_result_json(last, repeat));

    if (!json_mode) {
        std::cout << "write: out=" << last.output_path << " measures=" << last.measures
                  << " bytes=" << last.bytes << " incomplete_beats=" << last.incomplete_beats
                  << " lossy=" << (last.lossy ? "true" : "false");
        if (repeat > 1) {
            std::cout << " repeat=" << repeat;
        }
        std::cout << "\n";
    }
    for (const std::string& warning : last.warnings) {
        std::cerr << "aiaomr: warning: " << warning << "\n";
    }
    for (const assemble::LossyReason& reason : last.lossy_reasons) {
        std::cerr << "aiaomr: lossy: " << reason.code << ": " << reason.message << "\n";
    }
    return 0;
}

int run_cli(int argc, char** argv) {
    CLI::App app{"aiaomr: bass sheet image -> gp pipeline (M1: recognition + purify)"};
    app.set_version_flag("--version", std::string(kVersion));

    RunOptions options;
    CLI::App* run = app.add_subcommand("run", "run the pipeline on one image or a directory");
    run->add_option("--input", options.input,
                    "image file(s) or a directory; a list keeps the given order (V 的捕获顺序)")
        ->required()
        ->expected(1, -1);
    run->add_option("--out", options.out, "output directory")->required();
    run->add_option("--song", options.song, "ascii song name (default: input stem)");
    run->add_option("--strings", options.strings, "string count 4..12");
    run->add_option("--measure-index", options.measure_index,
                    "also write one measure staff review image (1-based display index; works with "
                    "--until staff|measure|write)");
    run->add_option("--class", options.class_arg, "auto|P|V|S (skips AI when set)");
    run->add_option("--rows", options.rows_arg,
                    "row plan: flat rows 'staff,tab' (exactly one staff -> bass target; tab/"
                    "number rows kept) or full '[ @page.system: ]row[,row...]' patterns "
                    "';'-separated, row token '[~]kind[:instrument][@track][*]'; whitespace "
                    "allowed around , ; : @ *; max 16 rows/system; skips AI row detection");
    run->add_option("--instruments", options.instruments_arg,
                    "explicit instrument→staves plan (top to bottom): "
                    "'[id=]instrument[:kind,kind...][*]' entries ';'-separated; omitted kinds use "
                    "instrument defaults, listed kinds are written exactly; implies CLI rows "
                    "(combine with --class to skip AI entirely)");
    run->add_option("--write-tracks", options.write_tracks_arg,
                    "tracks to write: target|all|<TrackId,...> (default target; explicit ids "
                    "select exactly those tracks)");
    run->add_option("--until", options.until, "recognition|purify|skeleton|staff|measure|write");
    run->add_flag("--musicxml", options.musicxml,
                  "also write <out>/<song>.musicxml for staff-only notation (--until write)");
    run->add_option("--provider", options.provider,
                    "deepseek|stub (default deepseek; stub requires --stub-path)");
    run->add_option("--stub-path", options.stub_path,
                    "stub replay input: response JSON file or fixture directory "
                    "(default: config [recognition] stub_path)");
    run->add_option("--config", options.configs,
                    "extra TOML config (repeatable; deep-merged in order over configs/*.toml; "
                    "run from the repository root)")
        ->expected(1, -1);
    run->add_option("--dump", options.dump_dir, "dump directory (default: <out>/dump)")
        ->expected(0, 1);
    run->add_option("--dump-training-glyphs", options.training_glyph_dump,
                    "TAB and non-TAB training candidate export directory (default off)");
    run->add_flag("--review", options.review, "write manual review images");
    run->add_option("--dump-level", options.dump_level_arg,
                    "dump granularity: json|eval|core|crops|full (default full)");
    run->add_option("--review-level", options.review_level_arg,
                    "review granularity: minimal|full (default full)");
    run->add_flag("--no-review", options.no_review,
                  "skip review artifacts (deterministic second run)");
    run->add_option("--review-root", options.review_root,
                    "review root (default: assessment/review, flat, overwritten each run)");
    run->add_option("--run-name", options.review_name,
                    "review folder custom name (default: --song or input stem)");
    run->add_option("--review-group", options.review_group, "single|P|V|S");
    run->add_flag("--json", options.json, "emit JSON events on stdout");
    std::string stitch_domain_arg;
    run->add_option("--stitch-domain", stitch_domain_arg,
                    "purify: explicit input domain scan|ordered_sequence|video_row "
                    "(default: config purify.stitch.stitch_domain)")
        ->check(CLI::IsMember({"scan", "ordered_sequence", "video_row"}));
    run->add_flag("--detect-systems", options.detect_systems,
                  "purify: detect score systems (default; compat no-op flag)");
    run->add_flag("--restack", options.restack,
                  "purify: restack pages into score-only systems (implies --detect-systems)");
    run->add_option(
        "--input-max-side-px", options.input_max_side_px,
        "purify: input downscale longest side in px (0=class default: P 8192, V/S 5120)");
    run->add_option("--page-max-side-px", options.page_max_side_px,
                    "purify: output page longest side in px (0=class default: P 8192, V/S 5120)");
    run->add_option("--window-systems", options.window_systems,
                    "skeleton/measure/review window target in systems (1..16, default 8; whole "
                    "pages are atomic, so a window may exceed N systems; --until purify "
                    "processes pages)")
        ->check(CLI::Range(1, 16));
    run->add_flag("--strict", options.strict,
                  "writer: refuse lossy output (--until write fails non-zero, no file)");
    run->add_option("--title", options.title, "writer: score title (default: --song)");
    run->add_option("--artist", options.artist, "writer: artist");
    run->add_option("--tabber", options.tabber, "writer: tabber");
    run->add_option("--tempo", options.tempo, "writer: BPM (0=未提供，assemble 按 120 并 warning)");
    run->add_option("--tuning", options.tuning,
                    "writer: tuning MIDI notes, low string first (e.g. 28 33 38 43)")
        ->expected(0, 7);
    run->add_option("--fret-count", options.fret_count, "writer: fret count (default 24)");
    run->add_option("--clef-transpose", options.clef_transpose,
                    "writer: clef transpose semitones (default -12)");

    // 开发/测试入口：ScoreDocument JSON -> .gp；不读图、不装配。
    // 产品路径是 run --until write（assemble_layout -> native encode）。
    std::string score_doc_path;
    std::filesystem::path write_out;
    std::filesystem::path write_dump;
    int write_repeat = 1;
    bool write_json = false;
    bool write_strict = false;
    CLI::App* write =
        app.add_subcommand("write", "write a .gp from a ScoreDocument JSON (dev/test entry)");
    write->add_option("--score-doc", score_doc_path, "ScoreDocument JSON (schema_version=3)")
        ->required();
    write->add_option("--out", write_out, "output .gp path")->required();
    write->add_option("--dump", write_dump, "dump directory (<dir>/writers/score_doc.json)");
    write->add_option("--repeat", write_repeat, "repeat writes for benchmarking")
        ->check(CLI::Range(1, 100000));
    write->add_flag("--json", write_json, "emit JSON events on stdout");
    write->add_flag("--strict", write_strict, "refuse lossy output (non-zero exit, no file)");

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& error) {
        // help/version 走 CLI11 的 Success(0)；其余解析/校验错误（缺必填 106、未知选项 109 等）
        // 统一映射为参数错误 3，与 outline 退出码契约一致。
        return exit_code_for_cli_parse(app.exit(error));
    }

    if (*run) {
        options.dump = options.dump || run->count("--dump") > 0;
        if (run->count("--review-root") > 0 && options.review_root.empty()) {
            return fail_bad_arguments("--review-root must not be empty", options.json);
        }
        const auto dump_level = parse_dump_level(options.dump_level_arg);
        if (!dump_level.has_value()) {
            return fail_bad_arguments("--dump-level must be json|eval|core|crops|full",
                                      options.json);
        }
        options.dump_level = *dump_level;
        const auto review_level = parse_review_level(options.review_level_arg);
        if (!review_level.has_value()) {
            return fail_bad_arguments("--review-level must be minimal|full", options.json);
        }
        options.review_level = *review_level;
        if (options.no_review) {
            options.review = false;
        }
        if (run->count("--stitch-domain") > 0) {
            options.stitch_domain = stitch_domain_arg;
        }
        // --rows/--write-tracks 语义参数错误统一退出码 3（在进入读图/清理前拒绝）。
        if (run->count("--rows") > 0 && run->count("--instruments") > 0) {
            return fail_bad_arguments("--rows and --instruments are mutually exclusive",
                                      options.json);
        }
        if (run->count("--instruments") > 0) {
            auto row_plan = parse_instruments(options.instruments_arg);
            if (!row_plan) {
                return fail_bad_arguments(row_plan.error().message, options.json);
            }
            options.row_plan = row_plan.take();
        } else if (run->count("--rows") > 0) {
            auto row_plan = parse_row_plan(options.rows_arg);
            if (!row_plan) {
                return fail_bad_arguments(row_plan.error().message, options.json);
            }
            options.row_plan = row_plan.take();
        }
        auto write_tracks = parse_write_tracks(options.write_tracks_arg);
        if (!write_tracks) {
            return fail_bad_arguments(write_tracks.error().message, options.json);
        }
        options.write_tracks = write_tracks.take();
        return run_command(options);
    }
    if (*write) {
        return write_command(score_doc_path, write_out, write_dump, write_repeat, write_json,
                             write_strict);
    }
    std::cout << app.help() << "\n";
    return 3;
}

} // namespace aiaomr::cli
